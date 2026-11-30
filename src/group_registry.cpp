#include "group_registry.h"

#include <QHash>

void GroupRegistry::addSource(IGroupSource* source) {
    if (source) m_sources.append(source);
}

QVector<desktop::GroupSpec> GroupRegistry::specs() const {
    QVector<desktop::GroupSpec> out;
    for (IGroupSource* src : m_sources) out.append(src->specs());
    return out;
}

IGroupSource* GroupRegistry::sourceFor(const desktop::GroupSpec& spec) const {
    for (IGroupSource* src : m_sources) {
        if (spec.sourceId == src->id()) return src;
    }
    return nullptr;
}

bool GroupRegistry::owns(const desktop::GroupSpec& spec,
                         const desktop::Item& item,
                         const desktop::Overrides& overrides) const {
    // 用户显式覆盖优先：只归属被指定的分组
    const auto it = overrides.constFind(item.path);
    if (it != overrides.constEnd()) {
        return it.value() == spec.id;
    }

    // 无覆盖：按来源自然判定
    IGroupSource* src = sourceFor(spec);
    return src && src->owns(spec, item);
}

bool GroupRegistry::acceptsDrop(const desktop::GroupSpec& spec) const {
    IGroupSource* src = sourceFor(spec);
    return src && src->acceptsDrop();
}

void GroupRegistry::assign(const QString& path, const desktop::GroupSpec& spec,
                           desktop::Overrides& overrides) const {
    if (IGroupSource* src = sourceFor(spec)) src->assign(path, spec.id, overrides);
}

void GroupRegistry::reset(const QString& path, const desktop::Overrides& overrides,
                          desktop::Overrides& out) const {
    out = overrides;
    IGroupSource* src = nullptr;
    const auto it = overrides.constFind(path);
    if (it != overrides.constEnd()) {
        // 覆盖值形如 "<sourceId>/..."，据此找到原来源
        const QString sid = it.value().section(QLatin1Char('/'), 0, 0);
        for (IGroupSource* s : m_sources) {
            if (s->id() == sid) { src = s; break; }
        }
    }
    if (src) src->reset(path, out);
    else out.remove(path);   // 未知来源：直接删除覆盖
}

QString GroupRegistry::migrateLegacySpecId(const QString& value) {
    // 旧版 groupOverrides 存的是分类索引（0..7）的纯数字字符串
    bool ok = false;
    const int cat = value.toInt(&ok);
    if (ok && cat >= 0 && cat < CategoryGroupSource::kCount)
        return CategoryGroupSource::specIdFor(cat);
    return value;   // 已是新格式
}
