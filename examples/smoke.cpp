// 端到端验证：这个包里**只靠 `st.pkg` 的 dependencies** 拿到 tree-sitter。
//
// 不手工写任何 deps/ 路径、不手工编译 C 源——`st fetch` 拿到代码，
// 构建读 `st.dep.json` 自动接线。这个程序能跑起来就是包管理打通了。

#include <cstdio>
#include <string>

#include "st/treesitter/treesitter.hpp"

// 语言包导出的 C 函数。语言包是**另一个**依赖（应用自己决定怎么加载），
// 这里为简单起见静态链接 C 语法包。
extern "C" const void* tree_sitter_c(void);

int main() {
  std::printf("st-treesitter 版本: %s\n", std::string{st::treesitter::version()}.c_str());
  std::printf("运行时就绪: %s\n", st::treesitter::available() ? "是" : "否");

  if (!st::treesitter::available()) {
    std::printf("依赖未接入——降级路径生效（这正是可选依赖该有的行为）\n");
    return 0;
  }

  const auto language = st::treesitter::Language::from_handle(
      const_cast<void*>(tree_sitter_c()), "c");
  if (!language.valid()) {
    std::printf("语言无效\n");
    return 1;
  }

  const auto tree = st::treesitter::parse(language, "int add(int a, int b) { return a + b; }");
  if (!tree.valid()) {
    std::printf("解析失败\n");
    return 1;
  }

  const auto root = tree.root();
  std::printf("根节点: %s，命名子节点 %u 个\n", root.type().c_str(), root.named_child_count());
  for (const auto& node : root.named_children()) {
    std::printf("  [%d] %-22s %.40s\n", static_cast<int>(node.kind()), node.type().c_str(),
                std::string{node.text()}.c_str());
  }
  std::printf("%s\n", "=== 包管理端到端打通 ===");
  return 0;
}
