# Omarchy 插件商店 (omarchy-plugin-store)

Omarchy 插件市场的**原生**桌面商店（Qt 6 / QML，无 WebView）。Omarchy 自己的插件市场是 `plugins.omarchy.org` 网页；这个应用把同样的目录和注册表搬到原生窗口里，并且能在应用里一键安装/卸载/更新。

![社区目录](docs/screenshot-catalog.png)

![插件详情](docs/screenshot-detail.png)

## 两个数据源

| 源 | 数据 | 安装方式 |
|---|---|---|
| **社区目录**（默认） | `plugins.omarchy.org/catalog.json`，6291 条真实插件：预览图、分类、类型、标签、星标、验证状态 | 调用 Omarchy 自己的 CLI：`omarchy plugin add <git-url> --enable --yes`；卸载 `omarchy plugin remove <id> --yes`；更新 `omarchy plugin update <id> --yes` |
| **官方注册表** | 新版注册表的只读 Browse API（`/plugins.json`，见 `omacom/omarchy-plugin-registry/docs/browse-api.md`）。当前正式域名还没切过来，会自动探测 `plugins.omarchy.org/plugins.json`，失败时用 E2E 环境 `plugins-2.omarchy.org` | 自己实现签名安装（官方 CLI 还只认 git URL）：`config.json` → `index/<pub>/<name>.json` → `revocations.json` 逐个 Ed25519 验签，tarball 校验 sha256，走完 `omarchy plugin validate` → 放进 `~/.config/omarchy/plugins/` → `rescanPlugins` → `omarchy plugin enable` |

注册表安装的信任链（按 `docs/client-spec.md`）：

- 首次运行拉取 `signing-key.pub` 并 **TOFU 固定**（存在 `~/.local/state/omarchy-plugin-store/signing-key.pub`），之后每个文件都必须过 Ed25519 验签；换 key 需删掉该文件（或 `OMARCHY_PLUGIN_SIGNING_KEY` 显式指定）。
- 签名文件有 `expires_at`，过期即拒绝；每个文件记录 `generation` 并拒绝回退（防镜像回滚打旧吊销列表）。
- `revocations.json` 拿不到/验不过就 **fail closed**，不允许安装。
- 解包前 `tar -tzf/-tvzf` 检查：拒绝绝对路径、`..`、符号链接/硬链接/设备文件；`manifest.id` 必须等于 `publisher.name`。

## 界面

- 左侧分类（带计数），顶部搜索、排序、来源切换、刷新、"已安装 N"（点了只看已安装）。
- 目录里有类型 chips（Bar widget / Service / Overlay …）。
- 右侧详情：预览大图、徽标（版本 / 类型 / 分类 / 许可 / 星标）、安装/卸载/更新、页面/仓库链接、命令、标签；注册表条目还显示 notices 警告、能力与访问（capabilities）、版本列表、README（Markdown 渲染）。
- 安装日志在详情底部滚动显示；底部状态栏显示数量、来源更新时间、正在进行的操作。
- 配色自动跟随 Omarchy 当前主题：读 `~/.config/omarchy/current/theme/colors.toml`（background/foreground/accent/color1..），没有就用暗色默认值。

![搜索](docs/screenshot-search.png)

![注册表](docs/screenshot-registry.png)

## 构建

### Arch / Omarchy

```sh
cd packaging
makepkg -si        # 或 yay -Bi .
```

依赖已在 PKGBUILD 里：`qt6-base qt6-declarative qt6-imageformats libsodium`（webp 预览图需要 `qt6-imageformats`）。

手动编：

```sh
qmake6 omarchy-plugin-store.pro && make -j$(nproc)
sudo make install   # 或直接 ./omarchy-plugin-store
```

### macOS（开发预览用）

```sh
brew install qt qtimageformats libsodium
qmake omarchy-plugin-store.pro && make -j8
./omarchy-plugin-store
```

macOS 上没有 `omarchy` 命令，应用只读浏览可用（安装按钮会提示需要 Omarchy）。想预览"可安装"外观：`OMARCHY_PLUGIN_STORE_FORCE_CLI=1 ./omarchy-plugin-store`。

## 命令行

```sh
omarchy-plugin-store                          # 启动 GUI
omarchy-plugin-store --source registry        # 直接打开注册表源
omarchy-plugin-store --query weather          # 带搜索词启动
omarchy-plugin-store --check-registry omarchy-demo/hello-bar   # 只验注册表签名链，不装
omarchy-plugin-store --install-registry omarchy-demo/hello-bar # 无界面签名安装
omarchy-plugin-store --shot out.png [--shot-delay 4000] [--row 3]  # 截图（offscreen 自检用）
```

环境变量：

- `OMARCHY_PLUGIN_STORE_REGISTRY`：覆盖注册表 base URL
- `OMARCHY_PLUGIN_SIGNING_KEY`：覆盖固定的签名公钥（base64，32 字节）
- `OMARCHY_PLUGIN_STORE_FORCE_CLI`：mac 预览时假装 `omarchy` 存在

## 目录结构

```
src/http.*            异步/同步 HTTP（磁盘缓存 + ETag，按浏览 API 的要求）
src/catalogmodel.*    catalog.json → 过滤/排序/分面的列表模型
src/registry.*        Browse API 的列表模型 + 详情请求
src/registryclient.*  签名数据平面：验签、有效期、generation、吊销、解包、安装
src/verifier.*        Ed25519（libsodium）与 sha256 工具
src/installed.*       `omarchy plugin list --json` + 目录扫描
src/installer.*       安装/卸载/更新任务 + 日志
src/theme.*           跟随 Omarchy 主题
qml/Main.qml, Card.qml, DetailPane.qml
```

## 性能

在 Apple Silicon（Qt 6.12，offscreen 测，含一次 304 重验证）实测：

| 指标 | 数值 |
|---|---|
| 冷启动 → 有数据可看 | ~0.52 s（进程初始化 ~0.13 s，QML 引擎加载 ~0.28 s，目录解析 ~0.09 s） |
| 第二次启动（304） | 先秒出缓存数据（stale-while-revalidate），后台静默重验证；内容变了才会重解析 |
| 解析 17 MB 目录 | ~93 ms，在 worker 线程（自写的流式 JSON 扫描，跳过 25 个不用的字段；QJsonDocument 要 ~180 ms 且峰值多 ~60 MB） |
| 搜索/排序/分类（纯 C++） | 搜索 1.5 ms、按星标排序 2 ms、切分类 <1 ms（预计算小写 haystack 与排序 key，6291 条） |
| 搜索（含 QML 视图刷新） | ~8.5 ms / 次，输入 130 ms 防抖 |
| 常驻 CPU | 0%（无动画时不刷帧） |
| 内存 | ~153 MB（数据就绪）→ ~172 MB（空闲、网格与预览图解码后）。构成：Qt 基础 ~35 MB、QML 引擎/场景 ~64 MB、目录模型 ~30 MB、解码的 WebP 预览 ~15–20 MB |
| 注册表源（无 6291 目录） | ~100 MB |

说明：内存的大头是 Qt Quick 运行时和预览图，不是数据本身；若要把常驻压到 100 MB 以下，下一步是把目录换成磁盘索引（SQLite）+ 分页查询、模型只保留当前页（未做，见"已知取舍"）。

`--bench` 可复现：`./omarchy-plugin-store --bench`（需要 `QT_QPA_PLATFORM=offscreen` 才会和窗口无关）。

## 已知取舍

- 注册表安装没走官方 CLI（它还不支持 `publisher/name`），如果哪天 `omarchy plugin add pub/name` 上线，可以把它换成 CLI 调用，签名逻辑仍保留在这里做预检。
- 目录安装用的就是官方 CLI，所以行为与官网给的安装命令一致（含校验、启用）。
- 目录的"更新时间"来自 catalog.json 缓存，靠 ETag 重验证，不是实时（stale-while-revalidate：先显示缓存，再后台对账）。
- 逐条数据在 QML 里仍然走 `data()` 里按需构造 QString，切到"磁盘索引 + 分页"能再省 ~30 MB 与启动时的解析。
- 注册表的 staging 数据大多是测试插件；正式切到 `plugins.omarchy.org` 后会自动切换（探测 `/plugins.json`）。
