// 验证 `semantic_spans`：逐个检查「VSCode 会着不同色」的那些点。
//
// ## 为什么按「点」验而不是按「数量」验
//
// 数量对了不等于着色对了——`semantic_spans` 若把整条
// `namespace st::app {` 染成一种色，条数也可能看着合理，但画面是错的。
//
// 所以这里对每一处**已知该有颜色的位置**，断言：
//   · 有一个 span 的起点/长度正好覆盖它；
//   · 那个 span 的 Kind 是预期的那个。
//
// 反过来也验：**不该有颜色的**位置（`int` 后的空格、`::` 两侧）不能被覆盖。

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "st/treesitter/treesitter.hpp"

extern "C" const void* tree_sitter_cpp(void);

namespace {

/// 截图里那段代码（原样抄，含 `#include <string>` 与 `namespace st::app`）。
constexpr std::string_view kSource =
    "#include <string>\n"
    "#include <vector>\n"
    "\n"
    "namespace st::app {\n"
    "\n"
    "struct CommonOptions {\n"
    "  std::uint32_t max_frames{0};\n"
    "};\n"
    "\n"
    "[[nodiscard]] auto parse_common_options(int argc, char** argv) -> Status;\n"
    "}\n";

/// 在源码里找 `needle` 的字节偏移（找不到返回 npos）。
[[nodiscard]] auto offset_of(std::string_view needle) -> std::size_t {
  return kSource.find(needle);
}

/// 某个字节位置**最内层**（区间最小）覆盖它的 span 是哪个。
[[nodiscard]] auto span_at(const std::vector<st::treesitter::Span>& spans, std::size_t at)
    -> const st::treesitter::Span* {
  const st::treesitter::Span* best = nullptr;
  for (const auto& span : spans) {
    if (span.begin <= at && at < span.end) {
      // 取最内层：区间更小的赢（与 `semantic_spans` 的“后写覆盖”语义一致）
      if (best == nullptr || (span.end - span.begin) < (best->end - best->begin)) best = &span;
    }
  }
  return best;
}

auto kind_name(st::treesitter::Kind kind) -> const char* {
  switch (kind) {
    case st::treesitter::Kind::Comment: return "Comment";
    case st::treesitter::Kind::String: return "String";
    case st::treesitter::Kind::Char: return "Char";
    case st::treesitter::Kind::Number: return "Number";
    case st::treesitter::Kind::Keyword: return "Keyword";
    case st::treesitter::Kind::Identifier: return "Identifier";
    case st::treesitter::Kind::Type: return "Type";
    case st::treesitter::Kind::PrimitiveType: return "PrimitiveType";
    case st::treesitter::Kind::Function: return "Function";
    case st::treesitter::Kind::Call: return "Call";
    case st::treesitter::Kind::Variable: return "Variable";
    case st::treesitter::Kind::Constant: return "Constant";
    case st::treesitter::Kind::Parameter: return "Parameter";
    case st::treesitter::Kind::Preprocessor: return "Preprocessor";
    case st::treesitter::Kind::Namespace: return "Namespace";
    case st::treesitter::Kind::Class: return "Class";
    case st::treesitter::Kind::Operator: return "Operator";
    case st::treesitter::Kind::Punctuation: return "Punctuation";
    default: return "Other";
  }
}

int failures = 0;

/// 断言：`text` 这段（取自源码里的唯一子串）被染成 `expected`。
void expect_kind(const std::vector<st::treesitter::Span>& spans, std::string_view text,
                 st::treesitter::Kind expected, const char* what) {
  const std::size_t at = offset_of(text);
  if (at == std::string_view::npos) {
    std::printf("  ✗ %-28s 源码里找不到「%.*s」\n", what, static_cast<int>(text.size()),
                text.data());
    ++failures;
    return;
  }
  const auto* span = span_at(spans, at);
  if (span == nullptr) {
    std::printf("  ✗ %-28s 「%.*s」没有被任何 span 覆盖\n", what, static_cast<int>(text.size()),
                text.data());
    ++failures;
    return;
  }
  if (span->kind != expected) {
    std::printf("  ✗ %-28s 「%.*s」是 %s，预期 %s\n", what, static_cast<int>(text.size()),
                text.data(), kind_name(span->kind), kind_name(expected));
    ++failures;
    return;
  }
  std::printf("  ✓ %-28s %s\n", what, kind_name(expected));
}

/// 同 `expect_kind`，但用 `anchor` 定位、断言锚点首字节处的类别。
///
/// 为何需要：`offset_of("int")` 会先在 `std::uint32_t` 里命中 `int` 子串，
/// 而我们要验的是 `int argc` 里的那个 `int`。用 `"int argc"` 当锚点才能指对。
void expect_kind_at(const std::vector<st::treesitter::Span>& spans, std::string_view anchor,
                    st::treesitter::Kind expected, const char* what) {
  const std::size_t at = offset_of(anchor);
  if (at == std::string_view::npos) {
    std::printf("  ✗ %-28s 源码里找不到锚点「%.*s」\n", what, static_cast<int>(anchor.size()),
                anchor.data());
    ++failures;
    return;
  }
  const auto* span = span_at(spans, at);
  if (span == nullptr) {
    std::printf("  ✗ %-28s 锚点「%.*s」处没有 span 覆盖\n", what,
                static_cast<int>(anchor.size()), anchor.data());
    ++failures;
    return;
  }
  if (span->kind != expected) {
    std::printf("  ✗ %-28s 锚点「%.*s」处是 %s，预期 %s\n", what,
                static_cast<int>(anchor.size()), anchor.data(), kind_name(span->kind),
                kind_name(expected));
    ++failures;
    return;
  }
  std::printf("  ✓ %-28s %s\n", what, kind_name(expected));
}

/// 断言：这个位置**不该**被任何 span 覆盖（空白、分隔符等）。
void expect_plain(const std::vector<st::treesitter::Span>& spans, std::size_t at,
                  const char* what) {
  if (const auto* span = span_at(spans, at); span != nullptr) {
    std::printf("  ✗ %-28s 不该有颜色，却有 %s\n", what, kind_name(span->kind));
    ++failures;
    return;
  }
  std::printf("  ✓ %-28s 无着色\n", what);
}

}  // namespace

int main() {
  const auto language =
      st::treesitter::Language::from_handle(const_cast<void*>(tree_sitter_cpp()), "cpp");
  if (!language.valid()) {
    std::printf("语言无效（依赖没接上？）\n");
    return 1;
  }

  const auto tree = st::treesitter::parse(language, kSource);
  if (!tree.valid()) {
    std::printf("解析失败\n");
    return 1;
  }

  const auto spans = st::treesitter::semantic_spans(tree);
  std::printf("共 %zu 条语义 span\n\n", spans.size());

  st::treesitter::Kind constexpr kType = st::treesitter::Kind::Type;
  st::treesitter::Kind constexpr kPrimitive = st::treesitter::Kind::PrimitiveType;
  st::treesitter::Kind constexpr kKeyword = st::treesitter::Kind::Keyword;
  st::treesitter::Kind constexpr kString = st::treesitter::Kind::String;
  st::treesitter::Kind constexpr kNamespace = st::treesitter::Kind::Namespace;
  st::treesitter::Kind constexpr kClass = st::treesitter::Kind::Class;
  st::treesitter::Kind constexpr kFunction = st::treesitter::Kind::Function;
  st::treesitter::Kind constexpr kPreproc = st::treesitter::Kind::Preprocessor;

  std::printf("── 截图里圈出的那 5 类点 ──\n");
  // ① `#include <string>` 里的 `string`：应是 String（不是 Keyword 整行一色）
  expect_kind(spans, "string", kString, "#include <string> 的 string");
  // ② ③ `st::app` 里的名字—— VSCode 染成命名空间色
  expect_kind(spans, "app", kNamespace, "namespace 的名字 app");
  // ④ `struct CommonOptions` 的 CommonOptions
  expect_kind(spans, "CommonOptions", kClass, "struct 的名字");
  // ⑤ `Status` —— 返回类型，应是 Type
  expect_kind(spans, "Status", kType, "返回类型 Status");
  // ⑥ `parse_common_options` —— 函数名
  expect_kind(spans, "parse_common_options", kFunction, "函数名");
  // ⑦ `uint32_t` —— 限定名里的类型名词
  expect_kind(spans, "uint32_t", kType, "uint32_t 类型名");
  // ⑧ `int` 内建类型
  // 调试：打印 int 所在 span 的**原始节点类型名**
  {
    const auto at = offset_of("int argc");
    std::printf("  [DEBUG] int 偏移 %zu\n", at);
    for (const auto& sp : spans) {
      if (sp.begin <= at && at < sp.end) {
        const std::string piece(kSource.substr(sp.begin, sp.end - sp.begin));
        std::printf("    span kind=%s range=[%zu,%zu) text=[%s]\n", kind_name(sp.kind), sp.begin,
                    sp.end, piece.c_str());
      }
    }
  }
expect_kind_at(spans, "int argc", kPrimitive, "int 内建类型（与用户类型分开）");
  // ⑨ `[[nodiscard]]` 的属性名
  expect_kind(spans, "nodiscard", kType, "[[nodiscard]] 属性（entity.name 一族）");

  std::printf("\n── 关键字交给词法器（tree-sitter 不把它当节点）──\n");
  // tree-sitter 只暴露**命名节点**，`namespace`/`struct`/`auto` 这些是匿名节点，
  // 不在 `named_children()` 里。所以它们**必然**不会被 `semantic_spans` 覆盖——
  // 这正是设计为「补充词法器」而不是「替代」的原因。
  expect_plain(spans, offset_of("namespace"), "namespace 关键字（由词法器染）");
  expect_plain(spans, offset_of("struct") , "struct 关键字（由词法器染）");

  std::printf("\n── 不该被整块吃掉的 ──\n");
  // `struct` 与 `CommonOptions` 之间的空格不该有颜色
  expect_plain(spans, offset_of("struct") + 6, "struct 与名字之间的空格");
  // `#include` 这个词本身仍是预处理色，但**不是**整行
  if (const auto* span = span_at(spans, offset_of("#include")); span != nullptr) {
    std::printf("  · #include 本身：%s（区间 %zu..%zu）\n", kind_name(span->kind), span->begin,
                span->end);
  }
  // 关键：`<string>` 那段必须是 String，不能是 Preprocessor
  expect_kind(spans, "string>", kString, "<string> 整段");

  std::printf("\n%s\n", failures == 0 ? "=== 全部符合预期 ===" : "=== 有不符合项 ===");
  return failures == 0 ? 0 : 1;
}
