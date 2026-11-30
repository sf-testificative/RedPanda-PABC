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
#ifndef CODECOMPLETIONPOPUP_H
#define CODECOMPLETIONPOPUP_H

#include <QAbstractListModel>
#include <QListView>
#include <QWidget>
#include <QStyledItemDelegate>
#include <QSet>
#include <memory>
#include "codecompletionlistview.h"
#include "../codesnippetsmanager.h"

class ColorSchemeItem;

enum class CodeCompletionType {
    Normal,
    KeywordsOnly
};

struct CodeCompletionItem {
    QString text;
    QString insertText;
    bool isSnippet = false;
};
using PCodeCompletionItem = std::shared_ptr<CodeCompletionItem>;

class CodeCompletionListModel : public QAbstractListModel {
    Q_OBJECT
public:
    explicit CodeCompletionListModel(const QList<PCodeCompletionItem>* items, QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    PCodeCompletionItem item(const QModelIndex &index) const;
    void notifyUpdated();

private:
    const QList<PCodeCompletionItem>* mItems;
};

class CodeCompletionListItemDelegate: public QStyledItemDelegate {
    Q_OBJECT
public:
    explicit CodeCompletionListItemDelegate(const QList<PCodeCompletionItem>* items,
                                            QWidget *parent = nullptr);

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

    const QColor &normalColor() const;
    void setNormalColor(const QColor &newNormalColor);

    const QFont &font() const;
    void setFont(const QFont &newFont);

    float lineHeightFactor() const;
    void setLineHeightFactor(float newLineHeightFactor);

    QColor currentSelectionColor() const;
    void setCurrentSelectionColor(const QColor &newCurrentSelectionColor);

private:
    const QList<PCodeCompletionItem>* mItems;
    QColor mNormalColor;
    QColor mCurrentSelectionColor;
    QFont mFont;
    float mLineHeightFactor;
};

class CodeCompletionPopup : public QWidget
{
    Q_OBJECT

public:
    explicit CodeCompletionPopup(QWidget *parent = nullptr);
    ~CodeCompletionPopup();

    void setKeypressedCallback(const KeyPressedCallback &newKeypressedCallback);
    void prepareSearch(const QString& preWord, const QSet<QString>& keywords);
    bool search(const QString& memberPhrase, bool autoHideOnSingleResult);

    PCodeCompletionItem selectedItem();

    const QString &memberPhrase() const;
    const QString &memberOperator() const;

    void setShowCodeSnippets(bool newShowCodeSnippets);
    void setIgnoreCase(bool newIgnoreCase);
    void setLineHeightFactor(float factor);
    void setCodeSnippets(const QList<PCodeSnippet> &newCodeSnippets);

    const QList<PCodeSnippet> &codeSnippets() const;

private:
    void filterList(const QString& member);
private:
    CodeCompletionListView * mListView;
    CodeCompletionListModel* mModel;
    QList<PCodeSnippet> mCodeSnippets;
    QList<PCodeCompletionItem> mFullCompletionItems;
    QList<PCodeCompletionItem> mCompletionItems;
    QString mMemberPhrase;
    QString mMemberOperator;
    int mShowCount;
    bool mShowCodeSnippets;
    bool mIgnoreCase;

    // QWidget interface
protected:
    void hideEvent(QHideEvent *event) override;

    // QObject interface
public:
    bool event(QEvent *event) override;
};

#endif // CODECOMPLETIONPOPUP_H
