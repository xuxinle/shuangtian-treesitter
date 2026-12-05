#pragma once

/// treesitter —— **tree-sitter 的 C++ 封装包**（霜天生态）。
///
/// 三方 C 库没有命名空间，直接 `#include` 会污染全局。本包的存在意义就是
/// 把那层污染挡在边界外：公共头**零 C 类型**，`TSParser`/`TSTree`/`TSNode`
/// 一个都不出现，全部藏在 pimpl 里。
///
/// ## 为什么包一层而不是直接用
///
/// `tree_sitter/api.h` 有数千行、几百个 C 符号。若它出现在应用的公共头里，
/// **每个**包含它的翻译单元都要解析一遍，而且"绕过封装直接用 C API"变得
/// 随手可做，封装层的错误处理与生命周期承诺就形同虚设。
///
/// 代价是每个节点多一次堆分配（见 `Node` 的注释）——只在遍历时短命存在，划算。
///
/// ## 跨语言归一（`Kind`）
///
/// tree-sitter 的**机制**跨语言统一（一套 `ts_node_*`），但**节点类型名**是
/// 每种语言各自的：C 的函数是 `function_definition`，Rust 的是 `function_item`；
/// C++ 的类叫 `class_specifier`，C 只有 `struct_specifier`。
///
/// 若应用直接拿 `Node::type()` 拼字符串判类别，每加一种语言都要改一遍应用代码。
/// `Kind` 把这层差异收进本包：应用写一次 `if (node.kind() == Kind::Function)`，
/// 对所有语言都成立。
///
/// 归一化是**增益而不是限制**：没进映射表的类型归 `Other`，`type()` 仍给出原名。
///
/// ## 依赖与降级
///
/// tree-sitter 运行时由本包的 `st.pkg` 以 **HTTP 包依赖**引入
///（`st fetch` 拉取、sha256 校验、内容寻址缓存）。
///
/// 若运行时不可用（`available() == false`），所有解析接口返回空结果、不崩溃——
/// 调用方据此降级。**别让缺失的可选依赖变成构建失败**。

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace st::treesitter {

/// 实现细节（不完整类型，定义在 `.cpp`）：持有 C 句柄与源码。
/// 头里只出现这两个名字，`TSTree`/`TSNode` 一概不出现。
struct TreeImpl;
struct NodeImpl;

/// 运行时是否就绪（tree-sitter 已下载并接进本次构建）。
[[nodiscard]] auto available() -> bool;

/// 本包的版本（`MAJOR.MINOR.PATCH`，与 `st.pkg` 的 `version` 同源）。
[[nodiscard]] auto version() -> std::string_view;

/// 源码中的一个位置（0 起算；列是**字节**偏移，不是显示列）。
struct Point {
  std::uint32_t row = 0;
  std::uint32_t column = 0;
};

/// 源码中的一段范围（半开区间 `[start, end)`）。
struct Range {
  Point start;
  Point end;
};

/// 语法节点的**归一化类别**（跨语言对齐的概念）。
///
/// 映射表在本包内维护（`src/kind_table.cpp`）。新加语言时只补表，应用侧一行不改。
enum class Kind {
  Other,          ///< 未归类（`type()` 仍有原名）
  Comment,        ///< 注释（行注释与块注释）
  String,         ///< 字符串字面量
  Char,           ///< 字符字面量
  Number,         ///< 数字字面量
  Keyword,        ///< 关键字与语言内建伪关键字
  Identifier,     ///< 标识符
  Type,           ///< 类型名（含用户定义的类型）
  /// 内建/原始类型（int/char/ool/oid…）。
  ///
  /// 为何要与会 Type 分开：编辑器的主题对两者用**不同颜色**。
  /// VSCode 的 C++ 语法把 int 标为 storage.type（浅色主题是红），
  /// 而 CommonOptions 这类用户类型是 ntity.name.type（青绿）。
  /// 只用一个 Type 就无法复现这个区别——实测：int 会被染成青绿，
  /// 与基准图不符。
  PrimitiveType,
  Function,       ///< 函数/方法**定义**（不含调用）
  Call,           ///< 函数/方法调用
  Variable,       ///< 变量声明
  Constant,       ///< 常量（`const`/宏等）
  Parameter,      ///< 参数声明
  Preprocessor,   ///< 预处理指令（C 系专有）
  Namespace,      ///< 命名空间/模块
  Class,          ///< 类/结构体/接口定义
  Operator,       ///< 运算符
  Punctuation,    ///< 标点与分隔符
};

/// 一次文本变更（相对**旧文本**的字节区间）。
///
/// 三个偏移都是字节口径，且满足 `start <= old_end`（tree-sitter 的前置条件）：
/// - `[start, old_end)` 是**旧文本**里被删掉的区间；
/// - `[start, new_end)` 是**新文本**里替进去的区间。
///
/// 插入：`old_end == start`；删除：`new_end == start`。
struct Edit {
  std::size_t start{0};
  std::size_t old_end{0};
  std::size_t new_end{0};
};

/// 一门语言（tree-sitter 的语法定义，由**语言包**提供）。
///
/// 语言包（如 `tree-sitter-cpp`）是独立产物，与运行时分开。本包只承载
/// "拿到了一门语言"，不决定语言包从哪来——那由应用定
///（动态库 `dlopen` / 静态链接 / 内置一组）。
class Language {
 public:
  Language() = default;

  /// 从已加载的语言构造。`handle` 必须是语言包导出的
  /// `tree_sitter_<lang>()` 的返回值；`name` 只用于日志与 `Kind` 查表
  ///（如 `"cpp"`——**必须**与映射表里的语言名一致，否则专属项匹配不到）。
  [[nodiscard]] static auto from_handle(void* handle, std::string_view name) -> Language;

  [[nodiscard]] auto valid() const -> bool { return raw_ != nullptr; }
  [[nodiscard]] auto name() const -> std::string_view { return name_; }

 private:
  void* raw_ = nullptr;   ///< `const TSLanguage*`——公共头不写它的类型
  std::string name_;

  friend auto parse(const Language& language, std::string_view source) -> class Tree;
  friend auto parse_incremental(const Language& language, std::string_view old_text,
                                std::string_view new_text, Edit edit, const class Tree& previous)
      -> class Tree;
};

/// 一个语法节点（值类型，可复制、可移动）。
///
/// **生命周期**：节点指向树内部，而 `TSNode` 只是树内部的下标——树销毁后全失效。
/// 本包让 `Node` 持有树的 `shared_ptr`，所以节点比树活得久也不会悬垂，
/// 代价只是一次原子递增。
class Node {
 public:
  Node() = default;

  /// 节点类型的原始名字（语法包定义的，如 `function_definition`）。空节点返回空串。
  [[nodiscard]] auto type() const -> std::string;

  /// 归一化类别（跨语言）。与 `type()` 并存：`type()` 是这门语言的说法，
  /// `kind()` 是跨语言的概念。
  [[nodiscard]] auto kind() const -> Kind;

  /// 在源码中的范围（行列，给人看）。
  [[nodiscard]] auto range() const -> Range;

  /// 起始字节偏移（半开区间的起点）。
  ///
  /// 为何除 `range()` 之外还要它：着色/高亮按**字节偏移**工作，
  /// 行列要再换算一次（且换错很容易静默偏一位）。
  [[nodiscard]] auto start_byte() const -> std::uint32_t;

  /// 节点的源码文本（视图指向树持有的源码副本）。
  [[nodiscard]] auto text() const -> std::string_view;

  /// 命名的子节点（排除标点、运算符等匿名节点）。
  [[nodiscard]] auto named_children() const -> std::vector<Node>;

  /// 命名的子节点个数（比 `named_children().size()` 省一次分配）。
  [[nodiscard]] auto named_child_count() const -> std::uint32_t;

  /// 按字段名取子节点（`name`/`parameters`/`body` 等）；没有则返回空节点。
  /// **字段名是各语言自己的**——拿不准就先用 `type()` 打印结构看。
  [[nodiscard]] auto child_by_field(std::string_view field) const -> Node;

  /// 下一个命名兄弟（同层遍历用）；没有则返回空节点。
  [[nodiscard]] auto next_sibling() const -> Node;

  [[nodiscard]] auto valid() const -> bool;

 private:
  std::shared_ptr<const NodeImpl> impl_;

  explicit Node(std::shared_ptr<const NodeImpl> impl);

  friend class Tree;
  friend auto parse(const Language& language, std::string_view source) -> Tree;
};

/// 语法树（一次解析的结果）。
class Tree {
 public:
  Tree() = default;
  Tree(Tree&&) noexcept;
  auto operator=(Tree&&) noexcept -> Tree&;
  Tree(const Tree&) = delete;
  auto operator=(const Tree&) -> Tree& = delete;
  ~Tree();

  [[nodiscard]] auto root() const -> Node;

  /// 是否有效（运行时缺失、语言无效、解析失败都会得到 false）。
  [[nodiscard]] auto valid() const -> bool;

  /// 解析时传入的源码副本（`Node::text()` 的视图指向它）。
  [[nodiscard]] auto source() const -> std::string_view;

 private:
  std::shared_ptr<TreeImpl> impl_;

  friend auto parse(const Language& language, std::string_view source) -> Tree;
  friend auto parse_incremental(const Language& language, std::string_view old_text,
                                std::string_view new_text, Edit edit, const Tree& previous)
      -> Tree;
};

/// 解析源码，返回语法树。语言无效或运行时缺失时返回 `valid() == false` 的空树。
[[nodiscard]] auto parse(const Language& language, std::string_view source) -> Tree;

/// 增量解析：在旧树上应用一次编辑，只重解受影响的部分。
///
/// ## 为何需要它（这是本包最重要的性能接口）
///
/// `parse()` 是**全量解析**，实测约 6 µs/行（release）：
///
/// | 行数 | 全量 | 增量（键入一个字） |
/// |---|---|---|
/// | 2000 | 11 ms | 通常 < 1 ms |
/// | 5000 | 29 ms | 同上 |
/// | 40000 | 241 ms | 同上 |
///
/// 增量之所以快：tree-sitter 保留了旧树结构与词法状态，`ts_tree_edit` 把
/// 编辑点之后的节点位置整体平移，然后只重解从编辑点起需要重解的那些节点。
/// 代价与**编辑规模**相关，与文件大小基本无关。
///
/// ## 用法（宿主必须持有上一次的树）
///
/// ```cpp
/// Tree tree = parse(language, first_text);
/// // …用户编辑…
/// tree = parse_incremental(language, old_text, new_text, edit, tree);
/// ```
///
/// `previous` 无效（首次/上一棵已被丢弃）时**自动退化为全量** `parse()`——
/// 调用方不需要分两种情况写。
///
/// ## `old_text` 为什么也要传
///
/// tree-sitter 的 `ts_tree_edit` 只改结构位置，**不持有源码**；而取节点文本要
/// 对着源码。所以本包把源码副本存在 `Tree` 里，增量时必须同时拿到旧源码
/// 才能把它拼接成新源码。
[[nodiscard]] auto parse_incremental(const Language& language, std::string_view old_text,
                                     std::string_view new_text, Edit edit, const Tree& previous)
    -> Tree;

/// 一个着色片段（相对源码的字节半开区间 `[begin, end)`）。
///
/// 用字节区间而不是行/列：编辑器的词法高亮本来就按字节偏移工作，
/// 转行/列再转回去只会多一层错。
struct Span {
  Kind kind{Kind::Other};
  std::size_t begin{0};
  std::size_t end{0};
};

/// 遍历语法树，取出**可着色**的片段（按类归并，按位置排序）。
///
/// 为何提供这个而不是让调用方自己走树：遍历 + 归并 + 过滤重叠是**每一步都有细节**
/// （嵌套节点的区间互相包含、同一类型名在不同层次重复出现）——写一次比每个
/// 应用各写一遍好。
///
/// 只输出**叶子级**的关键片段：注释、字符串、数字、字符。这些是结构解析真正比
/// 正则/词法器强的地方（多行字符串、原始字符串、嵌套块注释），而关键字/标识符
/// 用现成词法器更便宜。
///
/// 返回空 vector 表示“没有可用结果”（依赖缺失、语言无效、或源码里没这些节点）——
/// 调用方应当据此 **完整退回**自己的高亮，而不是把空结果当成“没有需着色的内容”。
[[nodiscard]] auto lexical_spans(const Language& language, std::string_view source)
    -> std::vector<Span>;

/// 同上，但直接取**树里存的源码副本**（增量解析的常规入口）。
///
/// 为何需要它：增量解析后的树自带新源码（`Tree::source()`），
/// 若强迫调用方再传一遍 `new_text`，两次一旦不一致就会静默出错。
/// 用树自己那份是**唯一的事实源**。
[[nodiscard]] auto lexical_spans(const Tree& tree) -> std::vector<Span>;

/// **语义着色片段**：把语法结构翻译成「这个字符该是什么颜色」。
///
/// ## 与 `lexical_spans` 的分工
///
/// | | `lexical_spans` | `semantic_spans` |
/// |---|---|---|
/// | 范围 | 只取词法器**容易判错**的边界（字符串/注释/数字） | 全语义类别（关键字/类型/函数/命名空间/预处理…） |
/// | 姿态 | **补充**：调用方自己的词法结果不去动，只盖这几类 | **接管**：这是完整结果，调用方不该再叠词法器 |
/// | 体积 | 小（只几个片段） | 大（每个标识符一条） |
///
/// 为什么需要后者：`namespace st::app` 里的 `st::app`、`struct Foo` 里的 `Foo`、
/// `[[nodiscard]]`、`#include <string>` 里的 `string` —— 这些点的颜色靠
/// **语法角色**决定，词法器看到的只是「一个标识符」或「一个 `<` 号」。
/// 猜不出来，只能问解析器。
///
/// ## 为何不直接改 `lexical_spans`
///
/// 它的语义是「只补充词法器判不准的地方」，体积小、可与词法器叠加。
/// 改成全量会把它变成一个**替代**接口，所有现有调用方的行为都会变。
/// 两个接口各有各的位置，不合并。
///
/// ## 返回顺序
///
/// 按 `begin` 升序。**外层节点先于内层**（父区间包含子区间的那个偏移位置，父在前）——
/// 调用方可直接按序覆盖，后写的不应盖掉先写的（同一偏移取第一个）。
[[nodiscard]] auto semantic_spans(const Tree& tree) -> std::vector<Span>;

}  // namespace st::treesitter
