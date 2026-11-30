#pragma once

#include "group_model.h"

#include <QString>
#include <QVector>

/**
 * 分组来源接口 —— 扩展点。
 *
 * 每一种「分组展示方式」实现一个 IGroupSource：
 *  - 分类来源：按扩展名聚合（当前默认）
 *  - 搜索来源：按关键词聚合（示例 / 可按需启用）
 *  - 未来任意来源：标签、最近使用、自定义规则等
 *
 * 视图、布局引擎、持久化只面向本接口与 GroupSpec 工作，
 * 因此新增分组类型无需修改它们。
 */
class IGroupSource {
public:
    virtual ~IGroupSource() = default;

    // 来源唯一 id，如 "category" / "search"；用于注册表与配置
    virtual QString id() const = 0;

    // 该来源当前提供的分组规格
    virtual QVector<desktop::GroupSpec> specs() const = 0;

    // 条目是否自然归属该分组（不含用户覆盖）
    virtual bool owns(const desktop::GroupSpec& spec,
                      const desktop::Item& item) const = 0;

    // 是否允许把图标拖入该分组以改写归属
    virtual bool acceptsDrop() const = 0;

    // 把条目显式分配到本来源的某个分组（写覆盖）
    virtual void assign(const QString& path, const QString& specId,
                        desktop::Overrides& overrides) const = 0;

    // 恢复该条目的自动判定（清除覆盖）
    virtual void reset(const QString& path,
                       desktop::Overrides& overrides) const = 0;
};

// ---------------------------------------------------------------- 分类来源
class CategoryGroupSource : public IGroupSource {
public:
    QString id() const override;

    QVector<desktop::GroupSpec> specs() const override;
    bool owns(const desktop::GroupSpec& spec,
              const desktop::Item& item) const override;
    bool acceptsDrop() const override;
    void assign(const QString& path, const QString& specId,
                desktop::Overrides& overrides) const override;
    void reset(const QString& path,
               desktop::Overrides& overrides) const override;

    // 分类规则（供来源自身使用）
    static int categoryFor(const QString& path);
    static QString categoryName(int cat);
    static QColor categoryColor(int cat);
    static QString specIdFor(int cat);
    static constexpr int kCount = 8;
};

// ---------------------------------------------------------------- 搜索来源
// 按关键词聚合文件名。关键词从 ini 的 [searchGroups] 读取，
// 未配置时不产生任何分组，因此不影响现有行为。
class SearchGroupSource : public IGroupSource {
public:
    QString id() const override;

    QVector<desktop::GroupSpec> specs() const override;
    bool owns(const desktop::GroupSpec& spec,
              const desktop::Item& item) const override;
    bool acceptsDrop() const override;
    void assign(const QString& path, const QString& specId,
                desktop::Overrides& overrides) const override;
    void reset(const QString& path,
               desktop::Overrides& overrides) const override;

    // 供注册表判断配置中是否有关键词
    static bool hasConfiguredKeywords();
};
