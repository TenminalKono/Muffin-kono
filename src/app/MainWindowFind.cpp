#include "app/MainWindow.h"
#include "editor/DocumentSearch.h"
#include "editor/EditorView.h"
#include "editor/FindBarWidget.h"
#include "editor/SourceEditorWidget.h"

#include <QFutureWatcher>
#include <QtConcurrentRun>

namespace {
using namespace muffin;
QPair<qsizetype, qsizetype> selectedSourceRange(DocumentTab* tab) {
  if (tab->hasSourcePane())
    return {tab->editor->selectionStart(), tab->editor->selectionEnd()};
  if (!tab->editorController.selection().hasCursor())
    return {0, 0};
  const auto range = tab->editorController.selection().selection();
  return {qMin(range.anchor.text.sourceOffset, range.focus.text.sourceOffset),
          qMax(range.anchor.text.sourceOffset, range.focus.text.sourceOffset)};
}

void applyFindHighlights(DocumentTab* tab, const SearchResults& results) {
  if (!tab)
    return;
  const SearchMatch active = results.selectedIndex >= 0 ? results.selectedMatch : SearchMatch{-1, 0, {}};
  if (tab->renderView)
    tab->renderView->setSearchHighlights(results.matches, active);
  if (tab->editor)
    tab->editor->setSearchHighlights(results.matches, active);
}

void clearFindHighlights(DocumentTab* tab) {
  if (!tab)
    return;
  if (tab->renderView)
    tab->renderView->clearSearchHighlights();
  if (tab->editor)
    tab->editor->clearSearchHighlights();
}

void showMatch(DocumentTab* tab, const SearchResults& results) {
  if (results.selectedIndex < 0) {
    tab->lastFindOffset = -1;
    clearFindHighlights(tab);
    tab->findBar->setResultInfo(-1, 0);
    return;
  }
  const auto& match = results.selectedMatch;
  tab->lastFindOffset = match.start;
  tab->lastFindLength = match.length;
  applyFindHighlights(tab, results);
  if (tab->hasSourcePane()) {
    tab->editor->setSelection(match.start, match.start + match.length);
    tab->editor->ensureCursorVisible();
    tab->synchronizeViewports(true);
  } else {
    tab->editorController.selectSourceRange(match.start, match.start + match.length);
    tab->renderView->scrollToCursorCentered();
  }
  tab->findBar->setResultInfo(results.selectedIndex, results.totalMatches);
}

struct SearchJobResult {
  SearchResults search;
  SourceTextChange sourceChange;
  QString replacement;
  PieceTable preparedText;
  QVector<qsizetype> mappedPositions;
};

// No worker touches a session, widget or mutable text buffer. Lifetime,
// cancellation and revision checks protect tab moves, closure and edits while
// a result is being computed. Replacement is committed only on the GUI thread.
template <typename Work, typename Finish> void runSearch(DocumentTab* tab, Work work, Finish finish) {
  tab->session.cancelBatch();
  if (tab->findCancellation)
    tab->findCancellation->store(true);
  const auto cancel = tab->findCancellation = std::make_shared<std::atomic_bool>(false);
  const quint64 revision = tab->session.document().revision();
  auto* watcher = new QFutureWatcher<SearchJobResult>(tab);
  const auto invalidate = [tab, cancel] {
    cancel->store(true);
    if (tab->findCancellation == cancel)
      tab->findBar->setResultInfo(0, 0);
  };
  QObject::connect(&tab->session, &DocumentSession::documentTextChanged, watcher, invalidate);
  QObject::connect(&tab->session, &DocumentSession::documentLocallyEdited, watcher, invalidate);
  QObject::connect(&tab->session, &DocumentSession::documentAboutToBeReplaced, watcher, invalidate);
  QObject::connect(tab->windowConnections, &QObject::destroyed, watcher, [cancel] { cancel->store(true); });
  QObject::connect(watcher, &QFutureWatcher<SearchJobResult>::finished, watcher, &QObject::deleteLater);
  QObject::connect(watcher, &QFutureWatcher<SearchJobResult>::finished, tab->windowConnections,
                   [tab, watcher, cancel, revision, finish = std::move(finish)] {
                     if (cancel->load() || tab->session.document().revision() != revision ||
                         tab->session.isOpenInProgress())
                       return;
                     auto result = watcher->result();
                     if (!result.search.canceled)
                       finish(std::move(result));
                   });
  tab->findBar->setSearchBusy();
  const PieceTable snapshot = tab->session.markdownText();
  watcher->setFuture(QtConcurrent::run([snapshot, cancel, work = std::move(work)] { return work(snapshot, cancel); }));
}
} // namespace

void muffin::MainWindow::showFindBar() {
  if (!tab_->findBar)
    return;
  if (tab_->viewMode() == DocumentViewMode::Split)
    tab_->focusEditor();
  tab_->findBar->setReplaceVisible(false);
  const auto range = selectedSourceRange(tab_);
  if (range.first >= 0 && range.second > range.first && range.second - range.first <= 4096) {
    const auto selected = tab_->backend->selectedText();
    if (!selected.isEmpty())
      tab_->findBar->setSearchText(selected);
  }
  tab_->lastFindOffset = -1;
  tab_->findBar->setVisible(true);
  tab_->findBar->activateFind();
  refreshFindHighlights();
}

void muffin::MainWindow::showReplaceBar() {
  showFindBar();
  tab_->findBar->setReplaceVisible(true);
  tab_->findBar->activateReplace();
}

void muffin::MainWindow::hideFindBar() {
  if (tab_->findCancellation)
    tab_->findCancellation->store(true);
  tab_->session.cancelBatch();
  clearFindHighlights(tab_);
  if (tab_->findBar)
    tab_->findBar->setVisible(false);
}

void muffin::MainWindow::refreshFindHighlights() {
  if (!tab_ || !tab_->findBar || !tab_->findBar->isVisible() || tab_->session.isOpenInProgress())
    return;
  auto* tab = tab_;
  const QString text = tab->findBar->searchText();
  const bool regularExpression = tab->findBar->regularExpressionEnabled();
  const bool caseSensitive = tab->findBar->caseSensitiveEnabled();
  if (text.isEmpty()) {
    if (tab->findCancellation)
      tab->findCancellation->store(true);
    tab->findCacheValid = false;
    tab->lastFindOffset = -1;
    clearFindHighlights(tab);
    tab->findBar->setResultInfo(0, 0);
    return;
  }
  if (tab->findCancellation)
    tab->findCancellation->store(true);
  const bool sameQuery = text == tab->lastFindText && regularExpression == tab->lastFindRegularExpression &&
                         caseSensitive == tab->lastFindCaseSensitive;
  if (sameQuery && tab->findCacheValid && tab->findRevision == tab->session.document().revision()) {
    applyFindHighlights(tab, tab->findCache);
    if (tab->findCache.totalMatches == 0)
      tab->findBar->setResultInfo(-1, 0);
    else if (tab->findCache.selectedIndex >= 0)
      tab->findBar->setResultInfo(tab->findCache.selectedIndex, tab->findCache.totalMatches);
    else
      tab->findBar->setResultInfo(-1, tab->findCache.totalMatches);
    return;
  }
  runSearch(
      tab,
      [=](const PieceTable& snapshot, const DocumentSearch::Cancellation& cancel) {
        return SearchJobResult{
            DocumentSearch::findAll(snapshot, text, {regularExpression, caseSensitive}, cancel),
            {}};
      },
      [=, this](SearchJobResult result) {
        if (tab_ != tab || !tab->findBar || !tab->findBar->isVisible() || tab->findBar->searchText() != text ||
            tab->findBar->regularExpressionEnabled() != regularExpression ||
            tab->findBar->caseSensitiveEnabled() != caseSensitive)
          return;
        if (!result.search.valid) {
          clearFindHighlights(tab);
          tab->findBar->setErrorText(tr("Invalid regular expression: %1").arg(result.search.error));
          return;
        }
        result.search.selectedIndex = -1;
        result.search.selectedMatch = {-1, 0, {}};
        tab->lastFindText = text;
        tab->lastFindRegularExpression = regularExpression;
        tab->lastFindCaseSensitive = caseSensitive;
        tab->lastFindOffset = -1;
        tab->lastFindLength = 0;
        tab->findRevision = tab->session.document().revision();
        tab->findCacheValid = true;
        tab->findCache = std::move(result.search);
        applyFindHighlights(tab, tab->findCache);
        if (tab->findCache.totalMatches == 0)
          tab->findBar->setResultInfo(-1, 0);
        else
          tab->findBar->setResultInfo(-1, tab->findCache.totalMatches);
      });
}

void muffin::MainWindow::performFind(const QString& text, bool forward, bool regularExpression, bool caseSensitive) {
  if (text.isEmpty() || tab_->session.isOpenInProgress()) {
    if (text.isEmpty())
      clearFindHighlights(tab_);
    return;
  }
  auto* tab = tab_;
  const auto selected = selectedSourceRange(tab);
  const bool sameQuery = text == tab->lastFindText && regularExpression == tab->lastFindRegularExpression &&
                         caseSensitive == tab->lastFindCaseSensitive;
  const qsizetype exclude =
      sameQuery && selected.first == tab->lastFindOffset && selected.second == tab->lastFindOffset + tab->lastFindLength
          ? tab->lastFindOffset
          : -1;
  const qsizetype offset = qMax<qsizetype>(0, forward ? selected.second : selected.first);
  if (tab->findCancellation)
    tab->findCancellation->store(true);
  if (sameQuery && tab->findCacheValid && tab->findRevision == tab->session.document().revision() &&
      tab->findCache.totalMatches == tab->findCache.matches.size()) {
    DocumentSearch::selectMatch(tab->findCache, offset, forward, exclude);
    showMatch(tab, tab->findCache);
    return;
  }
  runSearch(
      tab,
      [=](const PieceTable& snapshot, const DocumentSearch::Cancellation& cancel) {
        return SearchJobResult{DocumentSearch::findAll(snapshot, text, {regularExpression, caseSensitive}, cancel,
                                                       offset, forward, exclude),
                               {}};
      },
      [=, this](SearchJobResult result) {
        if (tab_ != tab || selectedSourceRange(tab) != selected || tab->findBar->searchText() != text ||
            tab->findBar->regularExpressionEnabled() != regularExpression ||
            tab->findBar->caseSensitiveEnabled() != caseSensitive)
          return;
        if (!result.search.valid) {
          clearFindHighlights(tab);
          tab->findBar->setErrorText(tr("Invalid regular expression: %1").arg(result.search.error));
          return;
        }
        tab->lastFindText = text;
        tab->lastFindRegularExpression = regularExpression;
        tab->lastFindCaseSensitive = caseSensitive;
        tab->findRevision = tab->session.document().revision();
        tab->findCacheValid = true;
        tab->findCache = std::move(result.search);
        showMatch(tab, tab->findCache);
      });
}

void muffin::MainWindow::performFindNext() {
  if (tab_->findBar)
    performFind(tab_->findBar->searchText(), true, tab_->findBar->regularExpressionEnabled(),
                tab_->findBar->caseSensitiveEnabled());
}

void muffin::MainWindow::performFindPrevious() {
  if (tab_->findBar)
    performFind(tab_->findBar->searchText(), false, tab_->findBar->regularExpressionEnabled(),
                tab_->findBar->caseSensitiveEnabled());
}

void muffin::MainWindow::performReplace(const QString& findText, const QString& replaceText, bool regularExpression,
                                        bool caseSensitive) {
  if (!tab_->session.isEditingAllowed() || findText.isEmpty())
    return;
  auto* tab = tab_;
  const auto selected = selectedSourceRange(tab);
  runSearch(
      tab,
      [=](const PieceTable& snapshot, const DocumentSearch::Cancellation& cancel) {
        return SearchJobResult{
            DocumentSearch::findAll(snapshot, findText, {regularExpression, caseSensitive}, cancel, selected.first),
            {}};
      },
      [=, this](SearchJobResult result) {
        if (tab_ != tab || !tab->session.isEditingAllowed() || selectedSourceRange(tab) != selected ||
            tab->findBar->searchText() != findText || tab->findBar->regularExpressionEnabled() != regularExpression ||
            tab->findBar->caseSensitiveEnabled() != caseSensitive)
          return;
        if (!result.search.valid) {
          clearFindHighlights(tab);
          tab->findBar->setErrorText(tr("Invalid regular expression: %1").arg(result.search.error));
          return;
        }
        const auto& match = result.search.selectedMatch;
        tab->lastFindText = findText;
        tab->lastFindRegularExpression = regularExpression;
        tab->lastFindCaseSensitive = caseSensitive;
        if (match.start < 0 || match.start != selected.first || match.start + match.length != selected.second) {
          showMatch(tab, result.search);
          return;
        }
        const QString replacement = DocumentSearch::expandReplacement(replaceText, match, regularExpression);
        if (tab->hasSourcePane())
          tab->editor->insertText(replacement);
        else
          tab->editorController.replaceSourceRangeWithUndo(match.start, match.length, replacement, tr("Replace"));
        tab->lastFindOffset = match.length == 0 && replacement.isEmpty() ? match.start : -1;
        tab->lastFindLength = 0;
        performFind(findText, true, regularExpression, caseSensitive);
      });
}

void muffin::MainWindow::performReplaceAll(const QString& findText, const QString& replaceText, bool regularExpression,
                                           bool caseSensitive) {
  if (!tab_->session.isEditingAllowed() || findText.isEmpty())
    return;
  auto* tab = tab_;
  const auto range = tab->editorController.selection().selection();
  const auto anchor = tab->hasSourcePane() ? tab->editor->anchorPosition() : range.anchor.text.sourceOffset;
  const auto cursor = tab->hasSourcePane() ? tab->editor->cursorPosition() : range.focus.text.sourceOffset;
  const auto viewport = tab->hasSourcePane() ? tab->editor->viewportPosition() : tab->renderView->viewportPosition();
  runSearch(
      tab,
      [=](const PieceTable& snapshot, const DocumentSearch::Cancellation& cancel) {
        SearchJobResult result;
        result.mappedPositions = {anchor, cursor, viewport.sourceOffset};
        result.search =
            DocumentSearch::replaceAll(snapshot.toString(), findText, replaceText, {regularExpression, caseSensitive},
                                       &result.replacement, cancel, &result.mappedPositions, &result.sourceChange);
        if (result.search.valid && !result.search.canceled && result.search.changed)
          result.preparedText = PieceTable(std::move(result.replacement));
        return result;
      },
      [=, this](SearchJobResult result) {
        if (tab_ != tab || !tab->session.isEditingAllowed() || tab->findBar->searchText() != findText ||
            tab->findBar->regularExpressionEnabled() != regularExpression ||
            tab->findBar->caseSensitiveEnabled() != caseSensitive)
          return;
        if (!result.search.valid) {
          clearFindHighlights(tab);
          tab->findBar->setErrorText(tr("Invalid regular expression: %1").arg(result.search.error));
          return;
        }
        if (result.search.changed) {
          auto afterViewport = viewport;
          afterViewport.sourceOffset = result.mappedPositions[2];
          const auto query = tab->findCancellation;
          const auto count = result.search.totalMatches;
          connect(
              &tab->session, &DocumentSession::batchEditFinished, tab->windowConnections,
              [tab, query, count](bool committed) {
                if (tab->findCancellation == query)
                  tab->findBar->setResultInfo(committed ? count - 1 : 0, committed ? count : 0);
              },
              Qt::SingleShotConnection);
          tab->findBar->setSearchBusy();
          tab->session.applyBatchAsync(std::move(result.preparedText), tr("Replace All"), anchor, cursor,
                                       result.mappedPositions[0], result.mappedPositions[1], viewport, afterViewport,
                                       std::move(result.sourceChange));
        } else {
          tab->findBar->setResultInfo(result.search.totalMatches - 1, result.search.totalMatches);
        }
        tab->lastFindOffset = -1;
      });
}
