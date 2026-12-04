// 验证增量解析：**正确性**（与全量等价）+ **性能**（真的更快）。
//
// ## 为什么两个都要验
//
// 只验性能 → 可能"很快但结果是错的"（树结构平移出错的最典型症状：
// 节点还在，但范围/文本全偏一位）。
// 只验正确性 → 可能"对了但没更快"（tree-sitter 若判定改动影响全局就会退全量，
// 那这个接口就没意义）。
//
// 所以这里做**逐节点等价对比**：把增量树与全量树的每个节点的
// （类型、起始字节、结束字节、文本）全比一遍。

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include "st/treesitter/treesitter.hpp"

extern "C" const void* tree_sitter_cpp(void);

namespace {

auto now_us() -> long long {
  return std::chrono::duration_cast<std::chrono::microseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

/// 把一棵树展开成可比较的签名序列（类型 + 字节区间 + 文本）。
auto flatten(const st::treesitter::Node& node, std::vector<std::string>& out) -> void {
  if (!node.valid()) return;
  std::string text{node.text()};
  // 换行压平，避免多行节点让输出难对齐
  for (auto& ch : text) {
    if (ch == '\n') ch = '|';
  }
  out.push_back(std::to_string(static_cast<int>(node.kind())) + "|" + node.type() + "|" +
                std::to_string(node.start_byte()) + "+" + std::to_string(text.size()) + "|" + text);
  for (const auto& child : node.named_children()) flatten(child, out);
}

auto signature(const st::treesitter::Tree& tree) -> std::vector<std::string> {
  std::vector<std::string> out;
  if (tree.valid()) flatten(tree.root(), out);
  return out;
}

/// 造一段有代表性的源码。
auto make_source(int units) -> std::string {
  const std::string unit = R"(// 注释 A
struct Widget {
  int id;
  const char* name;
  int compute(int a) const {
    const char* tag = "widget";
    /* 块注释 */
    return a + b + id;
  }
};

)";
  std::string text;
  for (int index = 0; index < units; ++index) text += unit;
  return text;
}

/// 在 `at` 处插入 `insertion`，返回（新文本, Edit）。
auto insert_at(std::string text, std::size_t at, std::string_view insertion)
    -> std::pair<std::string, st::treesitter::Edit> {
  st::treesitter::Edit edit;
  edit.start = at;
  edit.old_end = at;
  edit.new_end = at + insertion.size();
  text.insert(at, insertion);
  return {std::move(text), edit};
}

}  // namespace

int main() {
  const auto language =
      st::treesitter::Language::from_handle(const_cast<void*>(tree_sitter_cpp()), "cpp");
  if (!language.valid()) {
    std::printf("语言无效\n");
    return 1;
  }

  // ── ① 正确性：增量结果必须与全量**逐节点等价** ──
  std::printf("═══ 正确性 ═══\n");
  const std::string base = make_source(20);
  auto tree = st::treesitter::parse(language, base);
  std::string current = base;

  int mismatches = 0;
  // ① 在中间插入一整行
  {
    const std::size_t at = current.size() / 2;
    auto [next, edit] = insert_at(current, at, "int injected_middle = 7;\n");
    auto incremental = st::treesitter::parse_incremental(language, current, next, edit, tree);
    auto full = st::treesitter::parse(language, next);
    const auto lhs = signature(incremental);
    const auto rhs = signature(full);
    const bool same = lhs == rhs;
    std::printf("  中间插入：%s（节点 %zu vs %zu）\n", same ? "一致" : "**不一致**", lhs.size(),
                rhs.size());
    if (!same) {
      ++mismatches;
      for (std::size_t index = 0; index < std::min(lhs.size(), rhs.size()); ++index) {
        if (lhs[index] != rhs[index]) {
          std::printf("    首个差异 @%zu:\n      增量: %s\n      全量: %s\n", index,
                      lhs[index].c_str(), rhs[index].c_str());
          break;
        }
      }
    }
    tree = std::move(incremental);
    current = std::move(next);
  }
  // ② 行首插入
  {
    auto [next, edit] = insert_at(current, 0, "// 顶部新注释\n");
    auto incremental = st::treesitter::parse_incremental(language, current, next, edit, tree);
    auto full = st::treesitter::parse(language, next);
    const auto lhs = signature(incremental);
    const auto rhs = signature(full);
    const bool same = lhs == rhs;
    std::printf("  行首插入：%s\n", same ? "一致" : "**不一致**");
    if (!same) ++mismatches;
    tree = std::move(incremental);
    current = std::move(next);
  }
  // ③ 删除一段
  {
    const std::size_t start = current.size() / 3;
    const std::size_t length = 20;
    st::treesitter::Edit edit;
    edit.start = start;
    edit.old_end = start + length;
    edit.new_end = start;
    std::string next = current;
    next.erase(start, length);
    auto incremental = st::treesitter::parse_incremental(language, current, next, edit, tree);
    auto full = st::treesitter::parse(language, next);
    const auto lhs = signature(incremental);
    const auto rhs = signature(full);
    const bool same = lhs == rhs;
    std::printf("  删除一段：%s\n", same ? "一致" : "**不一致**");
    if (!same) ++mismatches;
    tree = std::move(incremental);
    current = std::move(next);
  }

  // ── ② 性能：大文件单字插入 ──
  std::printf("\n═══ 性能（单字插入）═══\n");
  std::printf("%-10s %-14s %-14s %s\n", "行数", "全量(ms)", "增量(ms)", "倍数");
  std::printf("%s\n", std::string(52, '-').c_str());

  for (const int units : {100, 500, 1500}) {
    const std::string big = make_source(units);
    const int lines = static_cast<int>(std::count(big.begin(), big.end(), '\n'));

    // 全量：连跑两次取较快的一次（排除首轮热身）
    long long full_best = -1;
    st::treesitter::Tree big_tree;
    for (int round = 0; round < 2; ++round) {
      const long long begin = now_us();
      big_tree = st::treesitter::parse(language, big);
      const long long elapsed = now_us() - begin;
      if (full_best < 0 || elapsed < full_best) full_best = elapsed;
    }

    // 增量：在中间插一个字符
    const std::size_t at = big.size() / 2;
    auto [next, edit] = insert_at(big, at, "x");
    long long inc_best = -1;
    for (int round = 0; round < 3; ++round) {
      const long long begin = now_us();
      auto result = st::treesitter::parse_incremental(language, big, next, edit, big_tree);
      const long long elapsed = now_us() - begin;
      if (inc_best < 0 || elapsed < inc_best) inc_best = elapsed;
      (void)result;
    }

    const double ratio =
        inc_best > 0
            ? static_cast<double>(full_best) / static_cast<double>(inc_best)
            : 0.0;
    std::printf("%-10d %-14.1f %-14.1f %.1fx\n", lines,
                static_cast<double>(full_best) / 1000.0,
                static_cast<double>(inc_best) / 1000.0, ratio);
  }

  std::printf("\n%s\n", mismatches == 0 ? "=== 增量与全量逐节点一致 ===" : "=== 有结构差异 ===");
  return mismatches == 0 ? 0 : 1;
}
