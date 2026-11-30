#pragma once

#include "group_model.h"
#include "group_source.h"

#include <QVector>
#include <QHash>

/**
 * 分组注册表：聚合所有 IGroupSource，对外提供统一查询。
 *
 * 视图只依赖注册表，不直接依赖任何具体分组类型。
 * 新增分组展示方式 = 实现一个 IGroupSource + addSource()，其余代码不动。
 */
class GroupRegistry {
public:
    void addSource(IGroupSource* source);   // 不接管所有权

    // 所有来源提供的分组规格（按注册顺序）
    QVector<desktop::GroupSpec> specs() const;

    // 找到能处理该分组的来源
    IGroupSource* sourceFor(const desktop::GroupSpec& spec) const;

    // 条目是否归属该分组：先应用用户覆盖，再退回来源的自然判定
    bool owns(const desktop::GroupSpec& spec, const desktop::Item& item,
              const desktop::Overrides& overrides) const;

    // 该分组是否允许接收拖入的图标
    bool acceptsDrop(const desktop::GroupSpec& spec) const;

    // 把条目分配到 spec（由对应来源写入覆盖）
    void assign(const QString& path, const desktop::GroupSpec& spec,
                desktop::Overrides& overrides) const;

    // 恢复条目的自动判定
    void reset(const QString& path, const desktop::Overrides& overrides,
               desktop::Overrides& out) const;

    // 旧 ini 值为分类索引（纯数字），迁移为新的稳定 spec id
    static QString migrateLegacySpecId(const QString& value);

private:
    QVector<IGroupSource*> m_sources;
};
