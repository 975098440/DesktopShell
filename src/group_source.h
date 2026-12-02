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

// ---------------------------------------------------------------- 热搜来源
// 把网络热搜作为虚拟分组展示：每个平台一个分组。
// 热搜条目以 "hot://<platform>/<rank>" 作为 path，链接存于 name 之外的 payload。
// 来源只读：不接受把本地图标拖入，也不改写归属。
class HotSearchGroupSource : public IGroupSource {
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

    static QString specIdFor(const QString& platform);
    static QString itemPath(const QString& platform, int rank);
    static QString platformFromItemPath(const QString& path);
};

// ---------------------------------------------------------------- 最近记录来源
// 两个只读虚拟分组：最近打开的文件 / 最近打开的文件夹。
// 条目 path 为 "recent://files/<md5>" 或 "recent://folders/<md5>"，
// url 存真实本地路径，单击由视图打开。
class RecentGroupSource : public IGroupSource {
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

    static QString specIdFor(const QString& kind);   // kind: files / folders
    static QString itemPath(const QString& kind, const QString& target);
    static QString kindFromItemPath(const QString& path);
};

// ---------------------------------------------------------------- 音乐来源
// 只读虚拟分组：显示当前播放器正在播放的曲目。
class MusicGroupSource : public IGroupSource {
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

    static QString specId();
    static QString itemPath();
};

// ---------------------------------------------------------------- 交互式搜索来源
// 用户输入关键词后生成的只读虚拟分组："搜索: <关键词>"。
// 条目 path 为 "query://result/<rank>"，url 存真实文件，单击直接打开。
// 关键词为空时不产生分组，因此不影响默认桌面。
class InteractiveSearchSource : public IGroupSource {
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

    void setKeyword(const QString& keyword) { m_keyword = keyword; }
    QString keyword() const { return m_keyword; }

    static QString specId();
    static QString itemPath(int rank);

private:
    QString m_keyword;
};

// ---------------------------------------------------------------- 自定义分组来源
// 与分类分组同类：网格排布、接受拖入、按路径覆盖持久化。
// 分组名称保存在 ini 的 [customGroups] names；归属由通用 groupOverrides 记录。
class CustomGroupSource : public IGroupSource {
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

    static QString specIdFor(const QString& name);
    static QStringList names();
    static bool add(const QString& name);
    static bool rename(const QString& specId, const QString& newName);
    static void remove(const QString& specId);
    static bool isCustomSpec(const QString& specId);
};
