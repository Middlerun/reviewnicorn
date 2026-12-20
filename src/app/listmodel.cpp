#include "listmodel.h"

QVariant VariantListModel::data(const QModelIndex &index, int role) const {
    if (role != Qt::UserRole || index.row() < 0 || index.row() >= rows.size()) return {};
    return rows[index.row()];
}

int VariantListModel::indexOf(const QString &id) const {
    for (int row = 0; row < rows.size(); row++) {
        if (rows[row].value("id").toString() == id) return row;
    }
    return -1;
}

void VariantListModel::setItems(const QList<QVariantMap> &items) {
    auto id = [](const QVariantMap &row) { return row.value("id").toString(); };
    const int before = int(rows.size());

    // Rows that kept their place at either end stay; whatever is between them is replaced.
    int head = 0;
    while (head < rows.size() && head < items.size() && id(rows[head]) == id(items[head])) head++;
    int tail = 0;
    while (tail < rows.size() - head && tail < items.size() - head
           && id(rows[rows.size() - 1 - tail]) == id(items[items.size() - 1 - tail])) tail++;

    const int removed = int(rows.size()) - head - tail;
    const int inserted = int(items.size()) - head - tail;
    if (removed > 0) {
        beginRemoveRows({}, head, head + removed - 1);
        rows.remove(head, removed);
        endRemoveRows();
    }
    if (inserted > 0) {
        beginInsertRows({}, head, head + inserted - 1);
        for (int offset = 0; offset < inserted; offset++) rows.insert(head + offset, items[head + offset]);
        endInsertRows();
    }
    for (int row = 0; row < rows.size(); row++) {
        const bool kept = row < head || row >= head + inserted;
        if (kept && rows[row] != items[row]) {
            rows[row] = items[row];
            emit dataChanged(index(row), index(row), {Qt::UserRole});
        }
    }
    if (before != rows.size()) emit countChanged();
}
