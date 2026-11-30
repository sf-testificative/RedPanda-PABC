/*
 * Copyright (C) 2020-2022 Roy Qu (royqh1979@gmail.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#include "codecompletionpopup.h"
#include "../settings.h"

#include <QKeyEvent>
#include <QVBoxLayout>
#include <QDebug>
#include <QApplication>
#include <QPainter>
#include <algorithm>

CodeCompletionPopup::CodeCompletionPopup(QWidget *parent) :
    QWidget(parent)
{
    setWindowFlags(Qt::Popup);
    mListView = new CodeCompletionListView(this);
    mModel=new CodeCompletionListModel(&mCompletionItems);
    CodeCompletionListItemDelegate* delegate = new CodeCompletionListItemDelegate(&mCompletionItems, this);
    QItemSelectionModel *m=mListView->selectionModel();
    mListView->setModel(mModel);
    delete m;
    mListView->setItemDelegate(delegate);
    setLayout(new QVBoxLayout());
    layout()->addWidget(mListView);
    layout()->setContentsMargins(0, 0, 0, 0);
    mListView->setFocus();

    mShowCount = 1000;
    mShowCodeSnippets = true;
    mIgnoreCase = false;
}

CodeCompletionPopup::~CodeCompletionPopup()
{
    delete mListView;
    delete mModel;
}

void CodeCompletionPopup::setKeypressedCallback(const KeyPressedCallback &newKeypressedCallback)
{
    mListView->setKeypressedCallback(newKeypressedCallback);
}

void CodeCompletionPopup::prepareSearch(const QString &/*preWord*/, const QSet<QString> &keywords)
{
    if (!isEnabled())
        return;
    mFullCompletionItems.clear();
    QSet<QString> added;
    foreach (const QString& keyword, keywords) {
        if (keyword.isEmpty() || added.contains(keyword))
            continue;
        added.insert(keyword);
        PCodeCompletionItem item = std::make_shared<CodeCompletionItem>();
        item->text = keyword;
        item->insertText = keyword;
        mFullCompletionItems.append(item);
    }
    if (mShowCodeSnippets) {
        foreach (const PCodeSnippet& snippet, mCodeSnippets) {
            if (!snippet || snippet->prefix.isEmpty())
                continue;
            PCodeCompletionItem item = std::make_shared<CodeCompletionItem>();
            item->text = snippet->prefix;
            item->insertText = snippet->code;
            item->isSnippet = true;
            mFullCompletionItems.append(item);
        }
    }
    std::sort(mFullCompletionItems.begin(), mFullCompletionItems.end(),
              [](const PCodeCompletionItem& item1, const PCodeCompletionItem& item2) {
                  return item1->text.compare(item2->text, Qt::CaseInsensitive) < 0;
              });
    mCompletionItems = mFullCompletionItems;
    mModel->notifyUpdated();
}

bool CodeCompletionPopup::search(const QString &memberPhrase, bool autoHideOnSingleResult)
{
    mMemberPhrase = memberPhrase;

    if (!isEnabled()) {
        hide();
        return false;
    }

    filterList(memberPhrase);
    mModel->notifyUpdated();

    if (!mCompletionItems.isEmpty()) {
        CodeCompletionListItemDelegate* delegate =
                dynamic_cast<CodeCompletionListItemDelegate*>(mListView->itemDelegate());
        if (delegate) {
            delegate->setCurrentSelectionColor(palette().highlight().color());
            delegate->setNormalColor(palette().color(QPalette::Text));
        }
        mListView->setCurrentIndex(mModel->index(0,0));
        if(mCompletionItems.count() == 1)
            if (autoHideOnSingleResult
                    || (memberPhrase.compare(mCompletionItems.front()->text, Qt::CaseInsensitive) == 0)) {
            return true;
        }
    } else {
        hide();
    }
    return false;
}

PCodeCompletionItem CodeCompletionPopup::selectedItem()
{
    if (isEnabled()) {
        int index = mListView->currentIndex().row();
        if (mListView->currentIndex().isValid()
                && (index<mCompletionItems.count()) ) {
            return mCompletionItems[index];
        } else {
            if (!mCompletionItems.isEmpty())
                return mCompletionItems.front();
            else
                return PCodeCompletionItem();
        }
    } else
        return PCodeCompletionItem();
}

void CodeCompletionPopup::filterList(const QString &member)
{
    mCompletionItems.clear();
    Qt::CaseSensitivity cs = mIgnoreCase ? Qt::CaseInsensitive : Qt::CaseSensitive;
    foreach (const PCodeCompletionItem& item, mFullCompletionItems) {
        if (member.isEmpty()
                || item->text.startsWith(member, cs)
                || item->text.contains(member, cs)) {
            mCompletionItems.append(item);
            if (mCompletionItems.count() >= mShowCount)
                break;
        }
    }
}

void CodeCompletionPopup::setShowCodeSnippets(bool newShowCodeSnippets)
{
    mShowCodeSnippets = newShowCodeSnippets;
}

const QList<PCodeSnippet> &CodeCompletionPopup::codeSnippets() const
{
    return mCodeSnippets;
}

void CodeCompletionPopup::setCodeSnippets(const QList<PCodeSnippet> &newCodeSnippets)
{
    mCodeSnippets = newCodeSnippets;
}

void CodeCompletionPopup::setIgnoreCase(bool newIgnoreCase)
{
    mIgnoreCase = newIgnoreCase;
}

const QString &CodeCompletionPopup::memberOperator() const
{
    return mMemberOperator;
}

const QString &CodeCompletionPopup::memberPhrase() const
{
    return mMemberPhrase;
}

void CodeCompletionPopup::setLineHeightFactor(float factor)
{
    CodeCompletionListItemDelegate* delegate =
            dynamic_cast<CodeCompletionListItemDelegate*>(mListView->itemDelegate());
    if (delegate)
        delegate->setLineHeightFactor(factor);
}

void CodeCompletionPopup::hideEvent(QHideEvent *event)
{
    mListView->setKeypressedCallback(nullptr);
    mCompletionItems.clear();
    mFullCompletionItems.clear();
    mMemberPhrase.clear();
    mMemberOperator.clear();
    QWidget::hideEvent(event);
}

bool CodeCompletionPopup::event(QEvent *event)
{
    bool result = QWidget::event(event);
    if (event->type() == QEvent::FontChange) {
        mListView->setFont(font());
        CodeCompletionListItemDelegate* delegate =
                dynamic_cast<CodeCompletionListItemDelegate*>(mListView->itemDelegate());
        if (delegate)
            delegate->setFont(font());
    }
    return result;
}

CodeCompletionListModel::CodeCompletionListModel(const QList<PCodeCompletionItem> *items, QObject *parent):
    QAbstractListModel(parent),
    mItems(items)
{

}

int CodeCompletionListModel::rowCount(const QModelIndex &) const
{
    return mItems->count();
}

QVariant CodeCompletionListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return QVariant();
    if (index.row()>=mItems->count())
        return QVariant();

    switch(role) {
    case Qt::DisplayRole:
        return mItems->at(index.row())->text;
    }
    return QVariant();
}

PCodeCompletionItem CodeCompletionListModel::item(const QModelIndex &index) const
{
    if (!index.isValid())
        return PCodeCompletionItem();
    if (index.row()>=mItems->count())
        return PCodeCompletionItem();
    return mItems->at(index.row());
}

void CodeCompletionListModel::notifyUpdated()
{
    beginResetModel();
    endResetModel();
}

void CodeCompletionListItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    PCodeCompletionItem item;
    if (mItems && index.isValid() && index.row()<mItems->count())
        item = mItems->at(index.row());
    if (item) {
        painter->save();
        painter->setFont(mFont);
        if (option.state & QStyle::State_Selected) {
            painter->fillRect(option.rect, mCurrentSelectionColor);
        }
        painter->setPen(mNormalColor);
        QRect rect = option.rect.adjusted(4, 0, -4, 0);
        int padding = (option.rect.height()-painter->fontMetrics().height())/2;
        painter->drawText(rect.adjusted(0, padding, 0, 0),
                          Qt::AlignLeft | Qt::AlignTop,
                          item->text);
        painter->restore();
    } else {
        QStyledItemDelegate::paint(painter, option, index);
    }
}

const QColor &CodeCompletionListItemDelegate::normalColor() const
{
    return mNormalColor;
}

void CodeCompletionListItemDelegate::setNormalColor(const QColor &newNormalColor)
{
    mNormalColor = newNormalColor;
}

const QFont &CodeCompletionListItemDelegate::font() const
{
    return mFont;
}

void CodeCompletionListItemDelegate::setFont(const QFont &newFont)
{
    mFont = newFont;
}

QSize CodeCompletionListItemDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QSize size = QStyledItemDelegate::sizeHint(option, index);
    size.setHeight(QFontMetrics(mFont).height()*mLineHeightFactor);
    return size;
}

float CodeCompletionListItemDelegate::lineHeightFactor() const
{
    return mLineHeightFactor;
}

void CodeCompletionListItemDelegate::setLineHeightFactor(float newLineHeightFactor)
{
    mLineHeightFactor = newLineHeightFactor;
}

QColor CodeCompletionListItemDelegate::currentSelectionColor() const
{
    return mCurrentSelectionColor;
}

void CodeCompletionListItemDelegate::setCurrentSelectionColor(const QColor &newCurrentSelectionColor)
{
    mCurrentSelectionColor = newCurrentSelectionColor;
}

CodeCompletionListItemDelegate::CodeCompletionListItemDelegate(const QList<PCodeCompletionItem> *items, QWidget *parent) :
    QStyledItemDelegate(parent),
    mItems(items)
{
    mNormalColor = qApp->palette().color(QPalette::Text);
    mCurrentSelectionColor = qApp->palette().highlight().color();
    mLineHeightFactor = 1.0;
}
