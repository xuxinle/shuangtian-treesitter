# shuangtian-treesitter

**tree-sitter 的 C++ 封装包**（霜天生态）。三方 C 库没有命名空间，直接 `#include`
会污染全局；本包把那层污染挡在边界外——**公共头零 C 类型**。

```cpp
#include "st/treesitter/treesitter.hpp"   // 不出现 TSParser/TSTree/TSNode

auto language = st::treesitter::Language::from_handle(tree_sitter_cpp(), "cpp");
auto tree = st::treesitter::parse(language, source);
for (const auto& node : tree.root().named_children()) {
  // node.kind() 是跨语言的概念，node.type() 是这门语言的说法
}
```

---

## 起步（三步）

```bash
# ① 取 tree-sitter 运行时与语言包（git 处理 TLS；包管理不替你下载）
git clone --depth 1 -b v0.27.2 https://github.com/tree-sitter/tree-sitter      tree-sitter
git clone --depth 1 -b v0.23.4 https://github.com/tree-sitter/tree-sitter-c    tree-sitter-c
git clone --depth 1 -b v0.23.4 https://github.com/tree-sitter/tree-sitter-cpp  tree-sitter-cpp

# ② 解析依赖（写 st.lock + 落内容寻址缓存）
st fetch

# ③ 构建并跑验证
st build spans --profile dev && ./build/dev/bin/spans.exe
```

`st.pkg` 里的路径按上面这个**并排放置**的约定写好。放别处就改那几行 `location` /
`optional_*`（绝对路径也支持）。

`framework.path` 指向霜天框架仓库，按你本地目录结构改。

---

## 为什么需要这层封装

`tree_sitter/api.h` 有数千行、几百个 C 符号。若它出现在应用的公共头里：

- **每个**包含它的翻译单元都要解析一遍（编译期成本）；
- 「绕过封装直接用 C API」变得随手可做，而封装层的错误处理与生命周期承诺就形同虚设。

因此 `TSParser` / `TSTree` / `TSNode` 全部藏在 pimpl 里。手段是最朴素的 pimpl：
C 类型只在 `.cpp` 出现，头文件用 `shared_ptr<不完整类型>` 持有。

代价是每个节点多一次堆分配——`Node` 只在遍历时短命存在，这点开销换
「公共头零 C 类型」是划算的。

### 生命周期

tree-sitter 的 `TSNode` 只是树内部的下标，树销毁后全部失效。本包让每个 `Node`
持有树的 `shared_ptr`，所以**节点比树活得久也不会悬垂**，代价只是一次原子递增。

---

## 跨语言归一（`Kind`）——本包最实用的部分

tree-sitter 的**机制**跨语言统一（一套 `ts_node_*`），但**节点类型名是每种语言各自的**：

| 概念 | C/C++ | Rust | Python |
|---|---|---|---|
| 函数定义 | `function_definition` | `function_item` | `function_definition` |
| 注释 | `comment` | `line_comment` / `block_comment` | `comment` |
| 字符串 | `string_literal` | `string_literal` / `raw_string_literal` | `string` |

若应用直接拿 `node.type()` 拼字符串判类别，**每加一种语言都要改一遍应用代码**。
`Kind` 把这层差异收进本包：

```cpp
if (node.kind() == Kind::Function) { ... }   // 对所有语言都成立
```

归一化是**增益而不是限制**：没进映射表的类型归 `Other`，`type()` 仍给出原名。

---

## 它擅长什么、不擅长什么

`lexical_spans()` 只输出**结构才有定论**的那几类：

| 构造 | 词法器（状态机/正则） | tree-sitter |
|---|---|---|
| 原始字符串 `R"d(...)d"` | ❌ 断在中间的引号 | ✅ 整段 |
| 转义引号 `"a\"b"` | ❌ 常判成结束 | ✅ 整段 |
| 跨行块注释 `/* ... */` | ⚠️ 需状态跟踪，易错 | ✅ 整段 |
| 关键字 / 标识符 | ✅ 又快又对 | 不必用 |

所以正确的用法不是「用 tree-sitter 接管高亮」，而是**用它纠正词法器会错的那几段**，
其余仍交给词法器。

---

## 依赖：tree-sitter 运行时

由 `st.pkg` 的 `dependencies` 声明。**获取方式由你定**——包管理负责的是
"知道它在哪、锁版、校验、接进构建"，而不是替你下载：

```bash
# 方式一：git clone（推荐，git 自己处理 TLS）
git clone --depth 1 -b v0.27.2 https://github.com/tree-sitter/tree-sitter

# 方式二：手工解压官方 tarball 到任意目录
```

然后把 `st.pkg` 里 `dependencies[0].source.location` 指过去，跑：

```bash
st fetch      # 解析版本 → 校验 → 落内容寻址缓存 → 写 st.lock
st build st_treesitter --profile dev
```

### 为什么不用 http 源

框架的 HTTP 客户端目前只认明文 `http://`（TLS 需运行时 dlopen，未接入），
而 GitHub 只提供 HTTPS。分工因此定为：**获取代码**用 git/解压，
**包管理**负责解析与接线——这也是绝大多数包管理的实际形态。

### 没装依赖会怎样

`available()` 返回 `false`，所有接口返回空结果、**不崩溃**。调用方据此降级。
这是设计行为，不是缺陷——**别让缺失的可选依赖变成构建失败**。

---

## 语言包

`Language::from_handle(void*, name)` 接收语言包导出的 `tree_sitter_<lang>()` 返回值。

**本包不负责加载语言包**：tree-sitter 的 API 里没有任何 `dlopen` 封装（已核对 `api.h`），
那是宿主应用的职责（`LoadLibrary`/`dlopen` + `dlsym`，或静态链接）。
本层不去包一层二手抽象——那只会让静态链接场景多绕一步。

加一门语言 = 加它的语法包依赖 + `src/treesitter.cpp` 的 `kKindTable` 补一段。

---

## 示例

```bash
st build smoke --profile dev && ./build/dev/bin/smoke.exe   # 解析一棵最小的语法树
st build spans --profile dev && ./build/dev/bin/spans.exe   # 验证原始字符串/跨行注释
```

`spans` 的输出是本包价值的直接展示：

```
[注释]   0..12   // 行注释
[字符串]  31..69  R"x(has "quotes" and|multiple lines)x"
[注释]  71..96   /* 块注释|   跨行 */
[数字] 109..111  42
```

---

## 许可

本包代码见 `LICENSE`。tree-sitter 运行时与各语法包各有其许可（MIT），
随依赖分发时请一并保留它们的 `LICENSE`。
