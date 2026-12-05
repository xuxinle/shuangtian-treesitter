#include "st/treesitter/treesitter.hpp"

#include <algorithm>
#include <cstddef>
#include <string>

// ─────────────────────────────────────────────────────────────────────
// 依赖探测：tree-sitter 是**可选**依赖（`deps/tree-sitter/`，不入库）。
//
// 用 `__has_include` 而不是构建期宏：这样「没拉依赖」与「拉了但没接进构建」
// 都能正确降级，不需要构建系统额外传 `-DST_HAS_TREE_SITTER`。
// ─────────────────────────────────────────────────────────────────────
#if __has_include("tree_sitter/api.h")
#include "tree_sitter/api.h"
#define ST_HAS_TREE_SITTER 1
#else
#define ST_HAS_TREE_SITTER 0
#endif

namespace st::treesitter {

auto available() -> bool { return ST_HAS_TREE_SITTER != 0; }

auto version() -> std::string_view { return "0.1.0"; }

// ─────────────────────────────────────────────────────────────────────
// 跨语言类别映射（`kind()` 的真相）。
//
// ## 为什么表长这样
//
// tree-sitter 的节点名是**语法包自己起的**，同一个概念在不同语言里名字不同：
//
// | 概念 | C/C++ | Python | Rust |
// |---|---|---|---|
// | 函数定义 | `function_definition` | `function_definition` | `function_item` |
// | 注释 | `comment` | `comment` | `line_comment` / `block_comment` |
// | 字符串 | `string_literal` | `string` | `string_literal` / `raw_string_literal` |
//
// 而且**中文命名也会撞**：Python 的 `string` 既可能是字面量也可能是类型注解里的
// 引用；所以表里没有的项就是 `Other`——宁可少归类，不可错归类（错归类会让高亮
// 颜色串到不该串的地方，比不染色更难看）。
//
// ## 怎么加语言
//
// 新加一种语言时：① 把语言包加进 `tools/fetch_deps.py`；② 在本表的
// `kKindTable` 里补该语言那一段；③ 应用侧一行不改。
// 名字拿不准时用 `node.type()` 打出来看（不要猜）。
// ─────────────────────────────────────────────────────────────────────
namespace {

struct KindEntry {
  std::string_view language;   ///< `"c"` / `"cpp"` / `"python"`；空串 = 对所有语言生效
  std::string_view type_name;  ///< tree-sitter 的节点类型名
  Kind kind;
};

// 顺序无关；同名冲突时**先匹配到者胜**（语言特定项放在通用项之前）。
constexpr KindEntry kKindTable[] = {
    // ── 通用（大多数语言都有这些名字）──
    {"", "comment", Kind::Comment},
    {"", "line_comment", Kind::Comment},
    {"", "block_comment", Kind::Comment},
    {"", "identifier", Kind::Identifier},
    {"", "number_literal", Kind::Number},
    {"", "integer_literal", Kind::Number},
    {"", "float_literal", Kind::Number},
    {"", "char_literal", Kind::Char},
    {"", "character", Kind::Char},

    // ── C ──
    {"c", "string_literal", Kind::String},
    {"c", "function_definition", Kind::Function},
    {"c", "call_expression", Kind::Call},
    {"c", "declaration", Kind::Variable},
    {"c", "type_identifier", Kind::Type},
    {"c", "primitive_type", Kind::PrimitiveType},
    {"c", "struct_specifier", Kind::Class},
    {"c", "enum_specifier", Kind::Class},
    {"c", "union_specifier", Kind::Class},
    {"c", "preproc_include", Kind::Preprocessor},
    {"c", "preproc_def", Kind::Preprocessor},
    {"c", "preproc_ifdef", Kind::Preprocessor},
    {"c", "preproc_if", Kind::Preprocessor},
    {"c", "preproc_else", Kind::Preprocessor},
    {"c", "parameter_declaration", Kind::Parameter},
    {"c", "field_identifier", Kind::Identifier},

    // ── C++ ──
    {"cpp", "string_literal", Kind::String},
    {"cpp", "raw_string_literal", Kind::String},
    // `#include <string>` 的 `<string>` 是 **system_lib_string**（不是 string_literal）。
    // 漏了这一条，整行只会命中 `preproc_include` → 全行一个颜色，
    // 而 VSCode 会把 `#include` 与 `<string>` 分开染。实测就栽在这里。
    {"cpp", "system_lib_string", Kind::String},
    {"c", "system_lib_string", Kind::String},
    {"cpp", "string_content", Kind::String},
    {"cpp", "concatenated_string", Kind::String},
    {"cpp", "function_definition", Kind::Function},
    {"cpp", "call_expression", Kind::Call},
    // `declaration` **不映射**到 Variable：它覆盖整条声明（`std::uint32_t max_frames{0};`），
    // 染色会盖掉里面的 `type_identifier`（`uint32_t`）与初始化器。
    // 让内层节点自己表态——`field_identifier` / `identifier` 的父链会告诉我们它是变量。
    {"cpp", "type_identifier", Kind::Type},
    // ⚠ cpp 段的 `primitive_type` 之前**漏了**（只有 c 段有）⇒ `int`/`char`/`bool`
    // 落到 Other，着色要靠词法器兜底。补上，与 c 段一致。
    {"cpp", "primitive_type", Kind::PrimitiveType},
    // `std::uint32_t` 里的 `std` / `st::app` 里的 `st`：限定名的名字段。
    // VSCode 把限定名整体按类型/命名空间色染（`entity.name.type` /
    // `entity.name.namespace`），所以这里也归到 Type——不映射的话它落到 Other，
    // 只有内层 Identifier 走过一遍（而 Identifier 不输出）⇒ 只剩 `uint32_t`
    // 有颜色、`std` 是黑的，与 VSCode 一眼可辨。
    {"cpp", "namespace_identifier", Kind::Type},
    // 结构体字段名（`max_frames`）：VSCode 的 `variable.other.member` 默认
    // 与正文同色，所以**故意不映射**——落到 Other 就不会被着色。
    // （旧行把 `field_identifier` 映射成 Identifier 只影响 c 语言段，这里不动。）
    // `[[nodiscard]]`：实测 VSCode 2026 浅色里它是**青绿**（与类型名同色），
    // 而不是关键字红。它属于 `entity.name` 一族，所以在 Kind 上用 Type。
    {"cpp", "attribute", Kind::Type},
    {"cpp", "attribute_declaration", Kind::Type},
    {"cpp", "attribute_specifier", Kind::Type},
    {"cpp", "primitive_type", Kind::PrimitiveType},
    {"cpp", "class_specifier", Kind::Class},
    {"cpp", "struct_specifier", Kind::Class},
    {"cpp", "enum_specifier", Kind::Class},
    {"cpp", "union_specifier", Kind::Class},
    {"cpp", "namespace_definition", Kind::Namespace},
    {"cpp", "preproc_include", Kind::Preprocessor},
    {"cpp", "preproc_def", Kind::Preprocessor},
    {"cpp", "preproc_ifdef", Kind::Preprocessor},
    {"cpp", "preproc_if", Kind::Preprocessor},
    {"cpp", "preproc_else", Kind::Preprocessor},
    {"cpp", "preproc_call", Kind::Preprocessor},
    {"cpp", "parameter_declaration", Kind::Parameter},
    {"cpp", "field_identifier", Kind::Identifier},
    {"cpp", "namespace_identifier", Kind::Namespace},

    // ── Python ──
    {"python", "string", Kind::String},
    {"python", "function_definition", Kind::Function},
    {"python", "class_definition", Kind::Class},
    {"python", "call", Kind::Call},
    {"python", "assignment", Kind::Variable},
    {"python", "type", Kind::Type},
    {"python", "parameters", Kind::Parameter},
    {"python", "decorator", Kind::Preprocessor},

    // ── Rust ──
    {"rust", "string_literal", Kind::String},
    {"rust", "raw_string_literal", Kind::String},
    {"rust", "function_item", Kind::Function},
    {"rust", "call_expression", Kind::Call},
    {"rust", "let_declaration", Kind::Variable},
    {"rust", "type_identifier", Kind::Type},
    {"rust", "primitive_type", Kind::Type},
    {"rust", "struct_item", Kind::Class},
    {"rust", "enum_item", Kind::Class},
    {"rust", "trait_item", Kind::Class},
    {"rust", "mod_item", Kind::Namespace},
    {"rust", "parameter", Kind::Parameter},
    {"rust", "attribute_item", Kind::Preprocessor},
    // ── Python 补充（string 已在上面；这里补 f-string 与类型注解）──
    {"python", "string_start", Kind::String},
    {"python", "string_end", Kind::String},
    {"python", "interpolation", Kind::String},

    // ── Go ──
    {"go", "interpreted_string_literal", Kind::String},
    {"go", "raw_string_literal", Kind::String},
    {"go", "rune_literal", Kind::Char},
    {"go", "function_declaration", Kind::Function},
    {"go", "method_declaration", Kind::Function},
    {"go", "call_expression", Kind::Call},
    {"go", "type_identifier", Kind::Type},
    {"go", "type_declaration", Kind::Class},
    {"go", "package_clause", Kind::Namespace},
    {"go", "parameter_declaration", Kind::Parameter},
    {"go", "var_declaration", Kind::Variable},
    {"go", "const_declaration", Kind::Constant},

    // ── Java ──
    {"java", "string_literal", Kind::String},
    {"java", "text_block", Kind::String},
    {"java", "character_literal", Kind::Char},
    {"java", "decimal_integer_literal", Kind::Number},
    {"java", "decimal_floating_point_literal", Kind::Number},
    {"java", "method_declaration", Kind::Function},
    {"java", "constructor_declaration", Kind::Function},
    {"java", "method_invocation", Kind::Call},
    {"java", "type_identifier", Kind::Type},
    {"java", "class_declaration", Kind::Class},
    {"java", "interface_declaration", Kind::Class},
    {"java", "enum_declaration", Kind::Class},
    {"java", "record_declaration", Kind::Class},
    {"java", "annotation_type_declaration", Kind::Class},
    {"java", "package_declaration", Kind::Namespace},
    {"java", "formal_parameter", Kind::Parameter},
    {"java", "annotation", Kind::Preprocessor},
    {"java", "marker_annotation", Kind::Preprocessor},

    // ── JavaScript ──
    {"javascript", "string", Kind::String},
    {"javascript", "template_string", Kind::String},
    {"javascript", "number", Kind::Number},
    {"javascript", "regex", Kind::String},
    {"javascript", "function_declaration", Kind::Function},
    {"javascript", "function_expression", Kind::Function},
    {"javascript", "arrow_function", Kind::Function},
    {"javascript", "method_definition", Kind::Function},
    {"javascript", "generator_function_declaration", Kind::Function},
    {"javascript", "call_expression", Kind::Call},
    {"javascript", "class_declaration", Kind::Class},
    {"javascript", "class", Kind::Class},
    {"javascript", "formal_parameters", Kind::Parameter},
    {"javascript", "property_identifier", Kind::Type},

    // ── TypeScript（在 JS 基础上多类型与接口）──
    {"typescript", "string", Kind::String},
    {"typescript", "template_string", Kind::String},
    {"typescript", "number", Kind::Number},
    {"typescript", "function_declaration", Kind::Function},
    {"typescript", "function_expression", Kind::Function},
    {"typescript", "arrow_function", Kind::Function},
    {"typescript", "method_definition", Kind::Function},
    {"typescript", "method_signature", Kind::Function},
    {"typescript", "call_expression", Kind::Call},
    {"typescript", "type_identifier", Kind::Type},
    {"typescript", "predefined_type", Kind::PrimitiveType},
    {"typescript", "type_alias_declaration", Kind::Type},
    {"typescript", "class_declaration", Kind::Class},
    {"typescript", "interface_declaration", Kind::Class},
    {"typescript", "enum_declaration", Kind::Class},
    {"typescript", "module", Kind::Namespace},
    {"typescript", "internal_module", Kind::Namespace},
    {"typescript", "formal_parameters", Kind::Parameter},
    {"typescript", "property_identifier", Kind::Type},

    // ── JSON ──
    {"json", "string", Kind::String},
    {"json", "number", Kind::Number},
    {"json", "pair", Kind::Type},

    // ── YAML ──
    {"yaml", "double_quote_scalar", Kind::String},
    {"yaml", "single_quote_scalar", Kind::String},
    {"yaml", "block_scalar", Kind::String},
    {"yaml", "string_scalar", Kind::String},
    {"yaml", "integer_scalar", Kind::Number},
    {"yaml", "float_scalar", Kind::Number},
    {"yaml", "boolean_scalar", Kind::Constant},
    {"yaml", "null_scalar", Kind::Constant},
    {"yaml", "block_mapping_pair", Kind::Type},
    {"yaml", "flow_pair", Kind::Type},
    {"yaml", "anchor_name", Kind::Function},
    {"yaml", "alias_name", Kind::Function},

    // ── TOML ──
    {"toml", "string", Kind::String},
    {"toml", "integer", Kind::Number},
    {"toml", "float", Kind::Number},
    {"toml", "boolean", Kind::Constant},
    {"toml", "bare_key", Kind::Type},
    {"toml", "quoted_key", Kind::Type},
    {"toml", "table", Kind::Class},
    {"toml", "table_array_element", Kind::Class},

    // ── Markdown ──
    {"markdown", "atx_heading", Kind::Class},
    {"markdown", "setext_heading", Kind::Class},
    {"markdown", "atx_h1_marker", Kind::Punctuation},
    {"markdown", "atx_h2_marker", Kind::Punctuation},
    {"markdown", "atx_h3_marker", Kind::Punctuation},
    {"markdown", "atx_h4_marker", Kind::Punctuation},
    {"markdown", "atx_h5_marker", Kind::Punctuation},
    {"markdown", "atx_h6_marker", Kind::Punctuation},
    {"markdown", "fenced_code_block", Kind::String},
    {"markdown", "indented_code_block", Kind::String},
    {"markdown", "code_fence_content", Kind::String},
    {"markdown", "fenced_code_block_delimiter", Kind::Punctuation},
    {"markdown", "link_destination", Kind::String},
    {"markdown", "link_label", Kind::String},
    {"markdown", "link_title", Kind::String},
    {"markdown", "block_quote_marker", Kind::Punctuation},
    {"markdown", "list_marker_star", Kind::Punctuation},
    {"markdown", "list_marker_minus", Kind::Punctuation},
    {"markdown", "list_marker_plus", Kind::Punctuation},
    {"markdown", "list_marker_dot", Kind::Punctuation},
    {"markdown", "thematic_break", Kind::Punctuation},
    {"markdown", "info_string", Kind::Type},

    // ── C# ──
    {"c_sharp", "string_literal", Kind::String},
    {"c_sharp", "verbatim_string_literal", Kind::String},
    {"c_sharp", "interpolated_string_expression", Kind::String},
    {"c_sharp", "character_literal", Kind::Char},
    {"c_sharp", "integer_literal", Kind::Number},
    {"c_sharp", "real_literal", Kind::Number},
    {"c_sharp", "method_declaration", Kind::Function},
    {"c_sharp", "constructor_declaration", Kind::Function},
    {"c_sharp", "local_function_statement", Kind::Function},
    {"c_sharp", "invocation_expression", Kind::Call},
    {"c_sharp", "identifier", Kind::Identifier},
    {"c_sharp", "class_declaration", Kind::Class},
    {"c_sharp", "struct_declaration", Kind::Class},
    {"c_sharp", "interface_declaration", Kind::Class},
    {"c_sharp", "enum_declaration", Kind::Class},
    {"c_sharp", "record_declaration", Kind::Class},
    {"c_sharp", "namespace_declaration", Kind::Namespace},
    {"c_sharp", "parameter", Kind::Parameter},
    {"c_sharp", "attribute_list", Kind::Preprocessor},

    // ── Kotlin ──
    {"kotlin", "string_literal", Kind::String},
    {"kotlin", "character_literal", Kind::Char},
    {"kotlin", "integer_literal", Kind::Number},
    {"kotlin", "real_literal", Kind::Number},
    {"kotlin", "function_declaration", Kind::Function},
    {"kotlin", "call_expression", Kind::Call},
    {"kotlin", "type_identifier", Kind::Type},
    {"kotlin", "user_type", Kind::Type},
    {"kotlin", "class_declaration", Kind::Class},
    {"kotlin", "object_declaration", Kind::Class},
    {"kotlin", "parameter", Kind::Parameter},
    {"kotlin", "annotation", Kind::Preprocessor},

    // ── Swift ──
    {"swift", "line_string_literal", Kind::String},
    {"swift", "multi_line_string_literal", Kind::String},
    {"swift", "integer_literal", Kind::Number},
    {"swift", "real_literal", Kind::Number},
    {"swift", "function_declaration", Kind::Function},
    {"swift", "init_declaration", Kind::Function},
    {"swift", "call_expression", Kind::Call},
    {"swift", "type_identifier", Kind::Type},
    {"swift", "user_type", Kind::Type},
    {"swift", "class_declaration", Kind::Class},
    {"swift", "protocol_declaration", Kind::Class},
    {"swift", "enum_declaration", Kind::Class},
    {"swift", "struct_declaration", Kind::Class},
    {"swift", "extension_declaration", Kind::Class},
    {"swift", "parameter", Kind::Parameter},
    {"swift", "attribute", Kind::Preprocessor},

    // ── Ruby ──
    {"ruby", "string", Kind::String},
    {"ruby", "string_content", Kind::String},
    {"ruby", "integer", Kind::Number},
    {"ruby", "float", Kind::Number},
    {"ruby", "method", Kind::Function},
    {"ruby", "singleton_method", Kind::Function},
    {"ruby", "call", Kind::Call},
    {"ruby", "class", Kind::Class},
    {"ruby", "module", Kind::Namespace},
    {"ruby", "constant", Kind::Type},
    {"ruby", "symbol", Kind::String},

    // ── PHP ──
    {"php", "string", Kind::String},
    {"php", "encapsed_string", Kind::String},
    {"php", "heredoc", Kind::String},
    {"php", "integer", Kind::Number},
    {"php", "float", Kind::Number},
    {"php", "function_definition", Kind::Function},
    {"php", "method_declaration", Kind::Function},
    {"php", "function_call_expression", Kind::Call},
    {"php", "class_declaration", Kind::Class},
    {"php", "interface_declaration", Kind::Class},
    {"php", "trait_declaration", Kind::Class},
    {"php", "enum_declaration", Kind::Class},
    {"php", "namespace_definition", Kind::Namespace},
    {"php", "namespace_use_declaration", Kind::Namespace},
    {"php", "simple_parameter", Kind::Parameter},
    {"php", "attribute_list", Kind::Preprocessor},
    {"php", "variable_name", Kind::Variable},

    // ── Lua ──
    {"lua", "string", Kind::String},
    {"lua", "number", Kind::Number},
    {"lua", "function_definition", Kind::Function},
    {"lua", "function_declaration", Kind::Function},
    {"lua", "function_call", Kind::Call},
    {"lua", "parameters", Kind::Parameter},

    // ── Bash ──
    {"bash", "string", Kind::String},
    {"bash", "raw_string", Kind::String},
    {"bash", "number", Kind::Number},
    {"bash", "function_definition", Kind::Function},
    {"bash", "command_name", Kind::Call},
    {"bash", "variable_name", Kind::Variable},

    // ── HTML ──
    {"html", "tag_name", Kind::Type},
    {"html", "attribute_name", Kind::Type},
    {"html", "attribute_value", Kind::String},
    {"html", "quoted_attribute_value", Kind::String},
    {"html", "doctype", Kind::Preprocessor},

    // ── CSS ──
    {"css", "rule_set", Kind::Class},
    {"css", "class_selector", Kind::Class},
    {"css", "id_selector", Kind::Class},
    {"css", "tag_name", Kind::Type},
    {"css", "property_name", Kind::Type},
    {"css", "plain_value", Kind::String},
    {"css", "string_value", Kind::String},
    {"css", "color_value", Kind::Number},
    {"css", "integer_value", Kind::Number},
    {"css", "float_value", Kind::Number},
    {"css", "at_keyword", Kind::Preprocessor},
    {"css", "important", Kind::Preprocessor},
    {"css", "function_name", Kind::Function},

};

/// 查表：先找语言特定项，再退到通项。
auto lookup_kind(std::string_view language, std::string_view type_name) -> Kind {
  Kind fallback = Kind::Other;
  for (const auto& entry : kKindTable) {
    if (entry.type_name != type_name) continue;
    if (entry.language.empty()) {
      if (fallback == Kind::Other) fallback = entry.kind;
    } else if (entry.language == language) {
      return entry.kind;        // 语言特定项优先
    }
  }
  return fallback;
}

}  // namespace

// ─────────────────────────────────────────────────────────────────────
// 两个 Impl —— 唯一持有 C 类型的地方。
//
// `TSNode` 在 api.h 里是**公开字段的结构体**，放进头文件就泄漏了；
// pimpl 把它挡在 .cpp 里，代价是每个 Node 多一次堆分配——
// 但 Node 只在遍历时短命存在，用这点换"公共头零 C 类型"是划算的。
// ─────────────────────────────────────────────────────────────────────
struct NodeImpl {
#if ST_HAS_TREE_SITTER
  TSNode node{};
#endif
  // 语言名：`kind()` 查表要靠它区分同名的不同语义
  // （如 Python 的 `string` 与 C 的 `string_literal`）。
  std::string language;
  // 树的引用：让节点比树活得久时不会悬垂（`TSNode` 只是指向树内部的下标，
  // 树一销毁就全部失效）。
  std::shared_ptr<const TreeImpl> tree;
};

struct TreeImpl {
#if ST_HAS_TREE_SITTER
  TSTree* tree = nullptr;
  const TSLanguage* language = nullptr;
#endif
  std::string language_name;   ///< 传下给每个 Node（`kind()` 查表用）
  std::string source;

  ~TreeImpl() {
#if ST_HAS_TREE_SITTER
    if (tree != nullptr) ts_tree_delete(tree);
#endif
  }
};

auto Language::from_handle(void* handle, std::string_view name) -> Language {
  Language language;
  language.raw_ = handle;
  language.name_ = std::string{name};
  return language;
}

// ─────────────────────────────────────────────────────────────────────
// parse
// ─────────────────────────────────────────────────────────────────────
auto parse(const Language& language, std::string_view source) -> Tree {
  Tree tree;
#if ST_HAS_TREE_SITTER
  if (language.raw_ == nullptr) return tree;      // 语言无效 → 空树

  auto impl = std::make_shared<TreeImpl>();
  impl->language = static_cast<const TSLanguage*>(language.raw_);
  impl->language_name = language.name_;
  impl->source = std::string{source};

  // 源码指针必须活到 tstree 建好（tree-sitter 只读一次、会把需要的东西拷进树）。
  // 这里用 impl->source 而不是调用方传来的 view——view 可能短命。
  TSParser* parser = ts_parser_new();
  if (parser == nullptr) return tree;
  if (!ts_parser_set_language(parser, impl->language)) {
    ts_parser_delete(parser);
    return tree;
  }

  TSInput input{};
  // tree-sitter 的 TSInput 用函数指针读源码；这里给一个直接把整个字符串
  // 递过去的实现（大文件也能工作，因为 tree-sitter 按需索取）。
  input.payload = &impl->source;
  input.read = [](void* payload, std::uint32_t byte_index, TSPoint position, std::uint32_t* bytes_read)
      -> const char* {
    (void)position;
    const auto* text = static_cast<const std::string*>(payload);
    if (byte_index >= text->size()) {
      *bytes_read = 0;
      return nullptr;
    }
    // 返回从 byte_index 起到结尾的指针；tree-sitter 会在下一个 read 里带新偏移回来。
    const char* start = text->data() + byte_index;
    *bytes_read = static_cast<std::uint32_t>(text->size() - byte_index);
    return start;
  };
  input.encoding = TSInputEncodingUTF8;

  impl->tree = ts_parser_parse(parser, nullptr, input);
  ts_parser_delete(parser);

  if (impl->tree == nullptr) return tree;
  tree.impl_ = std::move(impl);
#else
  (void)language;
  (void)source;
#endif
  return tree;
}


// ─────────────────────────────────────────────────────────────────────
// 增量解析
// ─────────────────────────────────────────────────────────────────────
namespace {

#if ST_HAS_TREE_SITTER
/// 字节偏移 → 行列（tree-sitter 的 `TSInputEdit` 同时要行列）。
///
/// 为何不能只给字节：`ts_tree_edit` 用行列更新节点的 **point** 字段
/// （`Node::range()` 直接取它）。只改字节会让范围信息与字节偏移不一致——
/// 症状是"着色位置对、但报错行号错"，很难归因。
auto point_at(std::string_view text, std::size_t byte) -> TSPoint {
  TSPoint point{0, 0};
  const std::size_t limit = std::min(byte, text.size());
  for (std::size_t index = 0; index < limit; ++index) {
    if (text[index] == '\n') {
      ++point.row;
      point.column = 0;
    } else {
      ++point.column;
    }
  }
  return point;
}
#endif

}  // namespace

auto parse_incremental(const Language& language, std::string_view old_text,
                       std::string_view new_text, Edit edit, const Tree& previous) -> Tree {
#if ST_HAS_TREE_SITTER
  // 前置条件不满足就直接全量——**不静默算出错误结果**。
  //
  // `ts_tree_edit` 对违反不变量的编辑"可能产生无意义的结果"（api.h 原话）。
  // 那种错误极难查：树看着正常、着色却莫名少一段。宁肯退全量。
  const bool sane = edit.start <= edit.old_end && edit.start <= new_text.size() &&
                    edit.old_end <= old_text.size() && edit.new_end <= new_text.size() &&
                    edit.new_end >= edit.start;
  if (!sane || !previous.valid() || previous.impl_ == nullptr ||
      previous.impl_->tree == nullptr || language.raw_ == nullptr) {
    return parse(language, new_text);
  }

  // 源码副本更新：老树没有源码概念，本包自己维护。
  // 用编辑区间把它拼成新文本——这同时是一次一致性校验（长度对不上就说明 edit 是错的）。
  std::string merged;
  merged.reserve(new_text.size());
  merged.append(old_text.substr(0, edit.start));
  merged.append(new_text.substr(edit.start, edit.new_end - edit.start));
  merged.append(old_text.substr(edit.old_end));
  if (merged != new_text) {
    // `edit` 与两份文本对不上（调用方算错了）。**退全量**并让源码取正确的那份。
    return parse(language, new_text);
  }

  // 复制旧树再编辑：`ts_tree_edit` 会原地改树，直接改 `previous` 会让调用方
  // 手里那棵树也变——而它可能还要用于别处（如上一帧的着色结果）。
  TSTree* edited = ts_tree_copy(previous.impl_->tree);
  if (edited == nullptr) return parse(language, new_text);

  TSInputEdit ts_edit{};
  ts_edit.start_byte = static_cast<std::uint32_t>(edit.start);
  ts_edit.old_end_byte = static_cast<std::uint32_t>(edit.old_end);
  ts_edit.new_end_byte = static_cast<std::uint32_t>(edit.new_end);
  ts_edit.start_point = point_at(old_text, edit.start);
  ts_edit.old_end_point = point_at(old_text, edit.old_end);
  ts_edit.new_end_point = point_at(new_text, edit.new_end);
  ts_tree_edit(edited, &ts_edit);

  // 带旧树解析：tree-sitter 会复用未受影响的部分，只重解编辑点附近。
  TSParser* parser = ts_parser_new();
  if (parser == nullptr) {
    ts_tree_delete(edited);
    return parse(language, new_text);
  }
  if (!ts_parser_set_language(parser, static_cast<const TSLanguage*>(language.raw_))) {
    ts_parser_delete(parser);
    ts_tree_delete(edited);
    return parse(language, new_text);
  }

  // 源码指针必须活到 parse 返回：用局部 `merged`（已在上面校验与 new_text 相等）。
  TSInput input{};
  input.payload = &merged;
  input.read = [](void* payload, std::uint32_t byte_index, TSPoint position,
                  std::uint32_t* bytes_read) -> const char* {
    (void)position;
    const auto* text = static_cast<const std::string*>(payload);
    if (byte_index >= text->size()) {
      *bytes_read = 0;
      return nullptr;
    }
    *bytes_read = static_cast<std::uint32_t>(text->size() - byte_index);
    return text->data() + byte_index;
  };
  input.encoding = TSInputEncodingUTF8;

  TSTree* reparsed = ts_parser_parse(parser, edited, input);
  ts_parser_delete(parser);
  ts_tree_delete(edited);   // `ts_parser_parse` 的返回值是新的引用，旧的不再需要

  if (reparsed == nullptr) return parse(language, new_text);

  auto impl = std::make_shared<TreeImpl>();
  impl->tree = reparsed;
  impl->language = static_cast<const TSLanguage*>(language.raw_);
  impl->language_name = std::string{language.name_};
  impl->source = std::move(merged);

  Tree result;
  result.impl_ = std::move(impl);
  return result;
#else
  (void)old_text;
  (void)edit;
  (void)previous;
  return parse(language, new_text);
#endif
}

// ─────────────────────────────────────────────────────────────────────
// Tree
// ─────────────────────────────────────────────────────────────────────
Tree::Tree(Tree&&) noexcept = default;
auto Tree::operator=(Tree&&) noexcept -> Tree& = default;
Tree::~Tree() = default;

auto Tree::valid() const -> bool { return impl_ != nullptr; }

auto Tree::source() const -> std::string_view {
  return impl_ != nullptr ? std::string_view{impl_->source} : std::string_view{};
}

auto Tree::root() const -> Node {
  if (impl_ == nullptr) return Node{};
#if ST_HAS_TREE_SITTER
  auto node_impl = std::make_shared<NodeImpl>();
  node_impl->node = ts_tree_root_node(impl_->tree);
  node_impl->language = impl_->language_name;
  node_impl->tree = impl_;
  return Node{std::move(node_impl)};
#else
  return Node{};
#endif
}

// ─────────────────────────────────────────────────────────────────────
// Node
// ─────────────────────────────────────────────────────────────────────
Node::Node(std::shared_ptr<const NodeImpl> impl) : impl_(std::move(impl)) {}

auto Node::valid() const -> bool {
#if ST_HAS_TREE_SITTER
  return impl_ != nullptr && ts_node_is_null(impl_->node) == false;
#else
  return false;
#endif
}

auto Node::type() const -> std::string {
#if ST_HAS_TREE_SITTER
  if (!valid()) return {};
  return std::string{ts_node_type(impl_->node)};
#else
  return {};
#endif
}

auto Node::kind() const -> Kind {
#if ST_HAS_TREE_SITTER
  if (!valid()) return Kind::Other;
  return lookup_kind(impl_->language, ts_node_type(impl_->node));
#else
  // 无依赖时没有节点可归类——但**仍然走一次查表**，
  // 理由：无依赖构建里 `lookup_kind` 若完全不调用，`-Werror=unused-function`
  // 会让构建失败（实测）。空类型名只会得到 `Other`，行为正确。
  return lookup_kind({}, {});
#endif
}

auto Node::range() const -> Range {
#if ST_HAS_TREE_SITTER
  if (!valid()) return {};
  const TSPoint start = ts_node_start_point(impl_->node);
  const TSPoint end = ts_node_end_point(impl_->node);
  return Range{Point{start.row, start.column}, Point{end.row, end.column}};
#else
  return {};
#endif
}

auto Node::start_byte() const -> std::uint32_t {
#if ST_HAS_TREE_SITTER
  if (!valid()) return 0;
  return ts_node_start_byte(impl_->node);
#else
  return 0;
#endif
}

auto Node::text() const -> std::string_view {
#if ST_HAS_TREE_SITTER
  if (!valid() || impl_->tree == nullptr) return {};
  const std::string& source = impl_->tree->source;
  const std::uint32_t start = ts_node_start_byte(impl_->node);
  const std::uint32_t end = ts_node_end_byte(impl_->node);
  if (start >= source.size() || end > source.size() || start > end) return {};
  return std::string_view{source}.substr(start, end - start);
#else
  return {};
#endif
}

auto Node::named_child_count() const -> std::uint32_t {
#if ST_HAS_TREE_SITTER
  if (!valid()) return 0;
  return ts_node_named_child_count(impl_->node);
#else
  return 0;
#endif
}

auto Node::named_children() const -> std::vector<Node> {
  std::vector<Node> children;
#if ST_HAS_TREE_SITTER
  if (!valid()) return children;
  const std::uint32_t count = ts_node_named_child_count(impl_->node);
  children.reserve(count);
  for (std::uint32_t index = 0; index < count; ++index) {
    auto child_impl = std::make_shared<NodeImpl>();
    child_impl->node = ts_node_named_child(impl_->node, index);
    child_impl->language = impl_->language;
    child_impl->language = impl_->language;
  child_impl->tree = impl_->tree;
    children.push_back(Node{std::move(child_impl)});
  }
#else
  (void)children;
#endif
  return children;
}

auto Node::child_by_field(std::string_view field) const -> Node {
#if ST_HAS_TREE_SITTER
  if (!valid()) return Node{};
  const std::string name{field};
  const TSFieldId id = ts_language_field_id_for_name(
      ts_node_language(impl_->node), name.c_str(), static_cast<std::uint32_t>(name.size()));
  if (id == 0) return Node{};
  const TSNode child = ts_node_child_by_field_id(impl_->node, id);
  if (ts_node_is_null(child)) return Node{};
  auto child_impl = std::make_shared<NodeImpl>();
  child_impl->node = child;
  child_impl->language = impl_->language;
  child_impl->tree = impl_->tree;
  return Node{std::move(child_impl)};
#else
  (void)field;
  return Node{};
#endif
}

auto Node::next_sibling() const -> Node {
#if ST_HAS_TREE_SITTER
  if (!valid()) return Node{};
  const TSNode sibling = ts_node_next_named_sibling(impl_->node);
  if (ts_node_is_null(sibling)) return Node{};
  auto sibling_impl = std::make_shared<NodeImpl>();
  sibling_impl->node = sibling;
  sibling_impl->language = impl_->language;
  sibling_impl->tree = impl_->tree;
  return Node{std::move(sibling_impl)};
#else
  return Node{};
#endif
}

// ─────────────────────────────────────────────────────────────────────
// lexical_spans —— 把语法树里“结构才有定论”的片段取出来
// ─────────────────────────────────────────────────────────────────────
namespace {

/// 从**已有树**里抽关键片段（lexical_spans 两个重载的共同实现）。
auto spans_of(const Tree& tree) -> std::vector<Span> {
  std::vector<Span> spans;
  if (!tree.valid()) return spans;

  // 只取这几类：它们的边界**词法器容易判错**（多行字符串、原始字符串、
  // 嵌套块注释、转义引号）。关键字/标识符用现成词法器更便宜，不必走这里。
  const auto interesting = [](Kind kind) {
    return kind == Kind::Comment || kind == Kind::String || kind == Kind::Number ||
           kind == Kind::Char;
  };

  // 深度优先：**先收父、再不下钻**——字符串里的转义序列、注释里的数字
  // 不该各自再染一次（嵌套区间会让调用方画出错误边界）。
  const auto walk = [&](const Node& node, auto&& self) -> void {
    if (!node.valid()) return;
    const auto kind = node.kind();
    if (interesting(kind)) {
      // 用字节偏移而不是行列：着色要的就是字节口径
      //（`text()` 的长度即字节长度，区间 = [start_byte, start_byte+len)）。
      const std::string_view text = node.text();
      const std::size_t begin = static_cast<std::size_t>(node.start_byte());
      spans.push_back(Span{kind, begin, begin + text.size()});
      return;   // 不再下钻：整段已被父节点覆盖
    }
    for (const auto& child : node.named_children()) self(child, self);
  };
  walk(tree.root(), walk);

  std::sort(spans.begin(), spans.end(),
            [](const Span& lhs, const Span& rhs) { return lhs.begin < rhs.begin; });
  return spans;
}

}  // namespace

auto lexical_spans(const Language& language, std::string_view source) -> std::vector<Span> {
  return spans_of(parse(language, source));
}

auto lexical_spans(const Tree& tree) -> std::vector<Span> { return spans_of(tree); }

namespace {

/// 哪些类别值得输出（默认主题里会染色、且词法器判不准的）。
///
/// 不收 `Identifier`：它是**大多数**节点，全收会得到几千条无效的 span，
/// 而它的默认色就是普通前景色——输出了也是白忙。
/// 不收 `Other`：`type()` 未归类，输出也不知染成什么色。
[[nodiscard]] auto semantic_interesting(Kind kind) -> bool {
  switch (kind) {
    case Kind::Comment:
    case Kind::String:
    case Kind::Char:
    case Kind::Number:
    case Kind::Keyword:
    case Kind::Type:
    case Kind::PrimitiveType:
    case Kind::Function:
    case Kind::Call:
    case Kind::Class:
    case Kind::Namespace:
    case Kind::Preprocessor:
    case Kind::Operator:
    case Kind::Punctuation:
    case Kind::Constant:
      return true;
    default:
      return false;
  }
}

/// 声明类节点里，颜色应该落在**名字子节点**上。
///
/// ## 为何不能直接给整声明着色
///
/// tree-sitter 的 `function_definition` 覆盖**整个函数**（从 `auto` 到闭包 `}`），
/// `class_specifier` 覆盖**整个类体**。直接用它着色 = 整块刷成一种颜色。
///
/// VSCode 的语义着色染的是**名字**：`struct` 一个颜色、`CommonOptions` 一个颜色。
/// 所以这里把声明节点换成“指向名字子节点”的条目。
struct NameTarget {
  const char* field;   ///< 名字所在字段。
  Kind kind;           ///< 该名字应该染成什么。
};

[[nodiscard]] auto name_target_for(Kind kind) -> const NameTarget* {
  static constexpr NameTarget kTargets[] = {
      {"declarator", Kind::Function},
      {"name", Kind::Class},
      {"name", Kind::Namespace},
      {"declarator", Kind::Variable},
      {"declarator", Kind::Parameter},
  };
  switch (kind) {
    case Kind::Function: return &kTargets[0];
    case Kind::Class: return &kTargets[1];
    case Kind::Namespace: return &kTargets[2];
    case Kind::Variable: return &kTargets[3];
    case Kind::Parameter: return &kTargets[4];
    default: return nullptr;
  }
}

/// 从 `declarator` 里剥出真正的名字节点。
///
/// ## 为何必须往下剥
///
/// cpp 的 `function_declarator` 覆盖 `parse_common_options(int argc) -> Status`
/// ——**整个**声明子，包括参数表与返回类型。直接给它染函数色，
/// 参数类型与返回类型就全被盖掉（实测：`Status` 变成 Variable 色）。
///
/// 函数指针/数组声明还会多套几层，所以这里做**循环剥壳**而不是固定层数。
[[nodiscard]] auto unwrap_declarator(const Node& node) -> Node {
  Node current = node;
  // 壳的层数有限（实测最多 3 层），用上限防止畸形语法死循环。
  for (int depth = 0; depth < 8 && current.valid(); ++depth) {
    const std::string_view type = current.type();
    const bool is_shell = type == "function_declarator" || type == "pointer_declarator" ||
                          type == "reference_declarator" || type == "array_declarator" ||
                          type == "parenthesized_declarator";
    if (!is_shell) return current;
    const auto inner = current.child_by_field("declarator");
    if (!inner.valid()) return current;
    current = inner;
  }
  return current;
}

/// 调用表达式的被调名字：限定名/成员表达式只取**最右一段**。
///
/// `obj.method()` 该染 `method`，把 `obj` 也染成函数色就错了。
[[nodiscard]] auto call_name_node(const Node& callee) -> Node {
  if (!callee.valid()) return callee;
  const std::string_view type = callee.type();
  if (type == "qualified_identifier" || type == "field_expression" ||
      type == "template_function" || type == "scoped_identifier") {
    const auto named = callee.child_by_field("name");
    if (named.valid()) return named;
    const auto children = callee.named_children();
    for (auto iterator = children.rbegin(); iterator != children.rend(); ++iterator) {
      if (iterator->kind() == Kind::Identifier) return *iterator;
    }
  }
  return callee;
}

}  // namespace

auto semantic_spans(const Tree& tree) -> std::vector<Span> {
  std::vector<Span> spans;
  if (!tree.valid()) return spans;

  const auto push_node = [&spans](const Node& node, Kind kind) {
    if (!node.valid()) return;
    const std::string_view text = node.text();
    if (text.empty()) return;
    const std::size_t begin = static_cast<std::size_t>(node.start_byte());
    spans.push_back(Span{kind, begin, begin + text.size()});
  };

  // 深度优先，但**只对叶子级语义节点着色**：
  //
  // · 声明类（函数/类/命名空间/变量/参数）→ 换成它们的名字子节点；
  // · 其余值得输出的类别 → 原样输出，并且**不再下钻**
  //   （字符串里的转义、注释里的数字不该各自再染一次）。
  const auto walk = [&](const Node& node, auto&& self) -> void {
    if (!node.valid()) return;
    const Kind kind = node.kind();

    if (kind == Kind::Call) {
      // 只染名字那段：整体 `foo(a, b)` 染成函数色会让参数也变色。
      push_node(call_name_node(node.child_by_field("function")), Kind::Call);
      // 参数里还有嵌套调用（`f(g(x))`），继续下钻。
      for (const auto& child : node.named_children()) self(child, self);
      return;
    }

    // ## 函数声明子的名字
    //
    // `function_declarator` 覆盖 `parse_common_options(int argc) -> Status`——**整段**。
    // 而 `declaration` 若映射到某个 Kind 会把函数名与返回类型全盖掉。
    //
    // 所以这里**按节点类型**识别它：剥壳后只染名字那一小段。
    // 这也覆盖了 `[[nodiscard]] auto f() -> Status;` 这种**声明而非定义**的形态
    // （它没有 `function_definition` 包裹，只有 `declaration`）。
    if (node.type() == "function_declarator") {
      const Node name = unwrap_declarator(node);
      const std::string_view name_type = name.valid() ? name.type() : std::string_view{};
      const bool is_plain_name = name_type == "identifier" || name_type == "field_identifier";
      if (is_plain_name) push_node(name, Kind::Function);
      // 参数表与返回类型里的语义节点（`int`、`Status`、默认值）还要过一遍。
      for (const auto& child : node.named_children()) {
        if (is_plain_name && child.start_byte() == name.start_byte()) continue;
        self(child, self);
      }
      return;
    }

    if (const NameTarget* target = name_target_for(kind); target != nullptr) {
      // 名字节点：`name` 字段直接用；`declarator` 要剥壳（见 `unwrap_declarator`）。
      Node name = node.child_by_field(target->field);
      if (name.valid() && std::string_view{target->field} == "declarator") {
        name = unwrap_declarator(name);
      }
      if (name.valid()) {
        // 名字之前/之后（`const`、参数表、返回类型）里面各有语义节点，要过一遍。
        for (const auto& child : node.named_children()) {
          if (child.start_byte() == name.start_byte()) continue;
          self(child, self);
        }
        // **只染名字那一段**，不是整个声明子。
        push_node(name, target->kind);
        return;
      }
      // 拿不到名字字段（某些语法形态）→ 退一步下钻找。
    }

    if (kind == Kind::Preprocessor) {
      // ## 预处理行**不整行**着色
      //
      // `preproc_include` 覆盖 `#include <string>` 整行。直接给它着色 = 整行一色，
      // 而 VSCode 是 `#include` 一个色、`<string>` 又一个色。
      //
      // 所以这里只染**指令词本身**（`#include`/`#define`/`#if`），
      // 行内其余部分（头文件名、宏名、表达式）交给内层节点自己表态。
      const std::string_view text = node.text();
      if (!text.empty()) {
        std::size_t end = 0;
        // `#` 后面跟着的字母序列（允许 `#  include` 这种带空白的写法）。
        while (end < text.size() && (text[end] == '#' || text[end] == ' ' || text[end] == '\t')) {
          ++end;
        }
        while (end < text.size() &&
               ((text[end] >= 'a' && text[end] <= 'z') || (text[end] >= 'A' && text[end] <= 'Z') ||
                text[end] == '_')) {
          ++end;
        }
        const std::size_t begin = static_cast<std::size_t>(node.start_byte());
        if (end > 0) spans.push_back(Span{Kind::Preprocessor, begin, begin + end});
      }
      // 内层节点（`system_lib_string`、宏名、条件表达式）各自染。
      for (const auto& child : node.named_children()) self(child, self);
      return;
    }

    if (semantic_interesting(kind)) {
      push_node(node, kind);
      return;   // 不再下钻：整段已被父节点覆盖
    }
    for (const auto& child : node.named_children()) self(child, self);
  };
  walk(tree.root(), walk);

  // 排序：按起点升序；**同起点时大区间在前**（父先于子）。
  //
  // 为何这样排：`#include <string>` 同时命中 `Preprocessor`（整行）与
  // 内层的 `String`（`<string>`）。调用方按序应用时，**后写的赢**——
  // 于是小区间（内层）排在后面就能盖掉外层，这正是我们要的：
  // `#include` 保持预处理色，`<string>` 单独成为字符串色。
  std::sort(spans.begin(), spans.end(), [](const Span& lhs, const Span& rhs) {
    if (lhs.begin != rhs.begin) return lhs.begin < rhs.begin;
    return (lhs.end - lhs.begin) > (rhs.end - rhs.begin);
  });
  return spans;
}

}  // namespace st::treesitter
