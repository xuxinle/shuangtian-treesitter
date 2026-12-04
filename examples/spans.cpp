// 验证 `lexical_spans`：它拿到的边界是否**真比词法器准**。
//
// 用 C++ 里最考验词法器的三种构造：
//   ① 原始字符串 `R"(...)"` —— 里面有引号、换行、甚至 `)"` 之外的任意字符
//   ② 带转义的字符串 `"a\"b"` —— 转义引号不能当结束
//   ③ 跨行块注释 `/* ... \n ... */`
// 词法器（正则/状态机）在这三种上极易判错，而语法解析有定论。

#include <cstdio>
#include <string>
#include <vector>

#include "st/treesitter/treesitter.hpp"

extern "C" const void* tree_sitter_cpp(void);

int main() {
  const std::string source = R"(// 行注释
const char* raw = R"delim(a "quoted" ) not-the-end
second line)delim";

const char* escaped = "a\"b\\c";

/* 块注释
   跨了三行
*/
int value = 42;
)";

  const auto language =
      st::treesitter::Language::from_handle(const_cast<void*>(tree_sitter_cpp()), "cpp");
  if (!language.valid()) {
    std::printf("语言无效（依赖未接入？）\n");
    return 1;
  }

  const auto spans = st::treesitter::lexical_spans(language, source);
  std::printf("取到 %zu 个片段：\n\n", spans.size());

  int comments = 0;
  int strings = 0;
  int numbers = 0;
  for (const auto& span : spans) {
    const char* label = "?";
    switch (span.kind) {
      case st::treesitter::Kind::Comment: label = "注释"; ++comments; break;
      case st::treesitter::Kind::String: label = "字符串"; ++strings; break;
      case st::treesitter::Kind::Number: label = "数字"; ++numbers; break;
      case st::treesitter::Kind::Char: label = "字符"; break;
      default: label = "其它"; break;
    }
    // 把换行压平，一行一条便于核对
    std::string text = source.substr(span.begin, span.end - span.begin);
    for (auto& ch : text) {
      if (ch == '\n') ch = '|';
      if (ch == '\r') ch = ' ';
    }
    if (text.size() > 62) text = text.substr(0, 62) + "…";
    std::printf("  [%-6s] %3zu..%-3zu  %s\n", label, span.begin, span.end, text.c_str());
  }

  // 关键断言：**原始字符串必须整段取出**（含中间的行与 `)"` 之外的引号）。
  // 这是词法器最容易断在 `"quoted"` 处的地方。
  bool raw_ok = false;
  for (const auto& span : spans) {
    if (span.kind != st::treesitter::Kind::String) continue;
    const std::string text = source.substr(span.begin, span.end - span.begin);
    if (text.find("second line") != std::string::npos) raw_ok = true;
  }

  std::printf("\n汇总：注释 %d，字符串 %d，数字 %d\n", comments, strings, numbers);
  std::printf("原始字符串整段取出: %s\n", raw_ok ? "是" : "否");
  std::printf("%s\n", raw_ok ? "=== lexical_spans 可用 ===" : "=== 原始字符串被截断了 ===");
  return raw_ok ? 0 : 1;
}
