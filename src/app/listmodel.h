#pragma once

#include <QAbstractListModel>
#include <QVariantMap>

/// A list of rows for QML, each a map with an "id". Setting a new list changes only the rows that differ,
/// so the views keep the delegates (and their state) of rows that stayed.
class VariantListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override { return {{Qt::UserRole, "item"}}; }

    int count() const { return int(rows.size()); }
    void setItems(const QList<QVariantMap> &items);
    const QList<QVariantMap> &items() const { return rows; }
    Q_INVOKABLE QVariantMap get(int row) const { return rows.value(row); }
    /// The position of the row with this id, or -1.
    Q_INVOKABLE int indexOf(const QString &id) const;

signals:
    void countChanged();

private:
    QList<QVariantMap> rows;
};
