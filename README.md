# Omarchy 插件商店 (omarchy-plugin-store)

Omarchy 插件市场的**原生**桌面商店（Qt 6 / QML，无 WebView）。Omarchy 自己的插件市场是 `plugins.omarchy.org` 网页；这个应用把同样的目录和注册表搬到原生窗口里，并且能在应用里一键安装/卸载/更新。

![社区目录](docs/screenshot-catalog.png)

![插件详情](docs/screenshot-detail.png)

## 两个数据源

| 源 | 数据 | 安装方式 |
|---|---|---|
| **社区目录**（默认） | `plugins.omarchy.org/catalog.json`，6291 条真实插件：预览图、分类、类型、标签、星标、验证状态。应用**不**把 17 MB JSON 读进内存，而是交给 `tools/ops-catalog`（Fujine 写的索引助手）建成 6.8 MB 的 SQLite 索引，界面按需分块取行 | 调用 Omarchy 自己的 CLI：`omarchy plugin add <git-url> --enable --yes`；卸载 `omarchy plugin remove <id> --yes`；更新 `omarchy plugin update <id> --yes` |
| **官方注册表** | 新版注册表的只读 Browse API（`/plugins.json`，见 `omacom/omarchy-plugin-registry/docs/browse-api.md`）。首次打开时探测 `plugins.omarchy.org/plugins.json`，失败时用 E2E 环境 `plugins-2.omarchy.org` | 自己实现签名安装（官方 CLI 还只认 git URL）：`config.json` → `index/<pub>/<name>.json` → `revocations.json` 逐个 Ed25519 验签，tarball 校验 sha256，走完 `omarchy plugin validate` → 放进 `~/.config/omarchy/plugins/` → `rescanPlugins` → `omarchy plugin enable` |

注册表安装的信任链（按 `docs/client-spec.md`）：

- 首次运行拉取 `signing-key.pub` 并 **TOFU 固定**，**按主机分开存**（`~/.local/state/omarchy-plugin-store/signing-key-<host>.pub`，staging 和生产的公钥互不干扰）；之后每个文件都必须过 Ed25519 验签，换 key 删掉该文件（或 `OMARCHY_PLUGIN_SIGNING_KEY` 显式指定）。
- 签名文件有 `expires_at`，**缺失或过期都拒绝**；每个文件记录 `generation` 并拒绝回退（防镜像回滚到旧吊销列表）。
- `revocations.json` 拿不到、验不过或结构不对都 **fail closed**，不允许安装。
- 解包前 `tar -tzf/-tvzf` 检查：拒绝绝对路径、`..`（按路径分量判）、符号链接/硬链接/设备文件；`manifest.id` 必须等于 `publisher.name`；tarball 顶层带一个目录也能认。
- 版本选最高非撤回版本（`QVersionNumber` 比较）；显式指定版本必须存在且未撤回。

## 界面与快捷键

左侧分类（带计数）、类型 chips、搜索、排序、来源切换、刷新、"已安装 N"（点了只看已安装）；右侧详情：预览大图、徽标、安装/卸载/更新、页面/仓库链接、安装命令（带复制）、标签、README / capabilities / notices / 版本列表、安装日志；底部状态栏与 toast。

| 快捷键 | 作用 |
|---|---|
| `/` 或 `Ctrl+F` | 聚焦搜索框（全选） |
| `Esc` | 搜索结果里：清空搜索 → 回到网格；网格里：关闭详情；浮层里：关闭 |
| 方向键 / `Home` / `End` / `PgUp` / `PgDn` | 网格里移动选中卡片（自动滚到可见） |
| `Enter` / `Space` | 打开选中卡片的详情；详情面板获得键盘焦点时 `Space`/`Enter` 触发安装 |
| `Ctrl+R` | 刷新当前数据源 |
| `Ctrl+1` / `Ctrl+2` | 切到 社区目录 / 官方注册表 |
| `Tab` | 网格 → 详情面板 |
| `?` | 快捷键速查浮层 |
| `Q`（或 `Ctrl+Q` / `Meta+Q`） | 退出 |
| 搜索框获得焦点时 | `/`、`Q`、`?` 等单键快捷键关闭，直接打字 |

卸载是两步确认（第一次点击变 `确认卸载`，3 秒内再点才删）。内置插件（`builtin`）不给卸载/更新。

## 跟随 Omarchy（按官方 app skill 的约定）

实现对齐 `omacom/omarchy` 的 `default/agents/skills/omarchy-make-app` 约定：

- **主题实时跟随**：读 `~/.local/state/omarchy/current/theme/colors.toml` 整份调色板（支持 `bg/fg/color0..7` 别名、带引号/裸色/行尾注释），判断亮/暗（`mode`、`light.mode` 或背景亮度），`QFileSystemWatcher` 监听（换主题替换文件和软链，重新挂监；盯最近存在的祖先目录，之后装 Omarchy 也不用重启）。没装 Omarchy 时用兜底深色 + `#FFD60A`。
- **圆角跟 Hyprland**：`radius` 来自 `hyprctl -j getoption decoration:rounding`，只在 Hyprland 事件套接字报 `configreloaded>>` 时重问，不轮询；没有 Hyprland 时按 Omarchy 默认尖角 0。面板/卡片/按钮用 `theme.radius`，小元素 `Math.min(4, theme.radius)`。
- **字号跟系统**：`textSize` 读 `~/.config/omarchy/shell.toml` 的 `[font] base-size`（默认 12，`omarchy display text size` 改的就是它），所有字号从它推导，并监听该文件。
- 强调色上的文字一律用 `accentForeground`（按亮度选黑/白）；亮色主题也验证过可读（warn/danger 文字在浅底上加深）。
- 窗口用 `QGuiApplication` + `setDesktopFileName("omarchy-plugin-store")`，配色为 `theme.background`。

![亮色主题](docs/screenshot-light.png)

![圆角预览](docs/screenshot-rounded.png)

## 性能

在 Apple Silicon（Qt 6.12，offscreen）实测，`--bench` / `--verify` 可复现：

| 指标 | 数值 |
|---|---|
| 冷启动 → 目录可看 | **~0.47 s**（QML 引擎加载 ~0.30 s 是主要耗时；目录模型在 engine 加载完成前 ~15 ms 就已就绪） |
| 首次建索引（无 DB） | 网络拉 17 MB JSON + `ops-catalog index` 137 ms（Fujine 解析 + SQLite 写）→ 6.8 MB DB |
| 之后每次启动 | 不解析 JSON：`ops-catalog serve` 起 + meta/facets + 首页查询 ~5 ms；后台用 ETag 条件请求重验证，200 才重建 |
| 查询 | 往返 1–7 ms（6291 条全文子串搜索 SQL 在索引助手内） |
| 搜索含 QML 刷新 | ~15 ms / 次，输入 130 ms 防抖；纯模型层 ~7 ms |
| 按需取块（滚到远处） | 4 ms（4×120 行块缓存） |
| 常驻 CPU | ~0% |
| 内存 | 就绪 ~102 MB → 空闲 ~122 MB（之前 153 → 168 MB）。大头是 Qt Quick 运行时；目录模型只占几 MB |

`--bench` 会打印上述所有数字；`--verify` 是隐藏的正确性自检（总数 6291、weather 107、Widgets 1632、排序、installed 过滤等，0 失败）。

## 构建

### Arch / Omarchy

```sh
cd packaging
makepkg -si        # 或 yay -Bi .
```

依赖已在 PKGBUILD：`qt6-base qt6-declarative qt6-imageformats libsodium`（webp 预览图要 `qt6-imageformats`）。`tools/ops-catalog.c` 由系统 `cc` 编译成 `ops-catalog` 并一起装到 `/usr/bin`（sqlite3 运行时 dlopen，不用 `-lsqlite3`）。

手动编：

```sh
qmake6 omarchy-plugin-store.pro && make -j$(nproc)
sudo make install
```

### macOS（开发预览）

```sh
brew install qt qtimageformats libsodium
qmake omarchy-plugin-store.pro && make -j8
./omarchy-plugin-store
```

mac 上没有 `omarchy` 命令，只能浏览；预览"可安装"外观用 `OMARCHY_PLUGIN_STORE_FORCE_CLI=1`。

## 命令行 / 环境变量

```sh
omarchy-plugin-store                          # 启动 GUI
omarchy-plugin-store --source registry        # 直接打开注册表源
omarchy-plugin-store --query weather          # 带搜索词启动
omarchy-plugin-store --check-registry omarchy-demo/hello-bar   # 只验注册表签名链
omarchy-plugin-store --install-registry omarchy-demo/hello-bar # 无界面签名安装（--install-version 指定版本）
omarchy-plugin-store --verify / --bench       # 隐藏：正确性自检 / 性能基准
omarchy-plugin-store --shot out.png [--shot-delay 4000] [--row 3]  # 离屏截图
```

- `OMARCHY_PLUGIN_STORE_REGISTRY`：注册表 base URL
- `OMARCHY_PLUGIN_SIGNING_KEY`：固定公钥覆盖（base64，32 字节）
- `OMARCHY_PLUGIN_STORE_CATALOG_HELPER`：`ops-catalog` 路径（默认 app 同目录 → PATH）
- `OMARCHY_PLUGIN_STORE_THEME_DIR` / `OMARCHY_PLUGIN_STORE_RADIUS`：预览用，换主题目录 / 指定圆角
- `OMARCHY_PLUGIN_STORE_FORCE_CLI`：mac 预览时假装 `omarchy` 存在

## 目录结构

```
src/http.*             异步/同步 HTTP（ETag 条件请求、重试）
src/cataloghelper.*    ops-catalog 子进程客户端（持久 serve，行 JSON 请求/应答）
src/catalogmodel.*     目录模型：SQLite 索引按需分块取行 + 筛选/排序状态
src/catalogentry.h     目录条目结构
src/registry.*         Browse API 列表模型 + 详情（32 条 LRU 缓存）
src/registryclient.*   签名数据平面：验签、有效期、generation、吊销、解包、安装
src/verifier.*         Ed25519（libsodium）与 sha256
src/installed.*        `omarchy plugin list --json`（异步）+ 目录扫描
src/installer.*        安装/卸载/更新任务 + 日志
src/theme.*            跟随 Omarchy 主题 / 圆角 / 字号
qml/Main.qml Card.qml DetailPane.qml SlimScrollBar.qml Spinner.qml
tools/ops-catalog.fj   SQLite 目录索引助手（Fujine）；tools/ops-catalog.c 是 emit-c 生成的 C99
```

## 已知取舍

- 目录搜索折叠只做 ASCII 大小写（SQLite `lower()`）；relevance 平局按原始星标。
- 注册表安装没走官方 CLI（它还不支持 `publisher/name`），签名逻辑保留在这里；等 CLI 支持后可替换成 CLI 调用（签名预检可保留）。
- 目录的"更新时间"是索引构建时间（`meta.built_at`），内容靠 ETag 重验证，不是实时。
- 注册表 staging（`plugins-2.omarchy.org`）里大多是测试插件；正式切到 `plugins.omarchy.org` 后自动切换。
- 还没有 i18n 目录（字符串已包 `qsTr()`，日后可加 translator + `src/i18n/*.json`）。
- 打包：本仓库带 PKGBUILD；Omarchy 官方 app 把包装在 `omacom/omarchy-pkgs`，要对齐的话把 packaging/ 搬过去即可。
