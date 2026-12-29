# tools/omart-catalog — SQLite 目录索引（Fujine）

`omart-catalog.fj` 是 [Fujine](../../fujine) 写的目录索引辅助程序，编译成一个 ~100 KB 的原生二进制；
`omart-catalog.c` 是 `fujine emit-c omart-catalog.fj` 生成的 C99（没装 fujine 的机器直接编译它）。

```sh
# 有 fujine（改 .fj 后重生成 .c）
~/projects/fujine/fujine build tools/omart-catalog.fj -o tools/omart-catalog
~/projects/fujine/fujine emit-c tools/omart-catalog.fj > tools/omart-catalog.c

# 没有 fujine（构建时 qmake 走的就是这条）
cc -O2 -std=c99 tools/omart-catalog.c -o omart-catalog     # 不需要 -lsqlite3：运行时 dlopen libsqlite3
```

## 子命令

- `omart-catalog index <catalog.json> <db.sqlite> [etag]` — 把 17 MB 目录建成 6.8 MB 的 SQLite 索引（写 `.tmp` 再改名），输出 `{"ok":true,"count":6291,"took_ms":..}`。
- `omart-catalog serve <db.sqlite>` — 常驻子进程，stdin/stdout 每行一个 JSON：

| 请求 | 应答 |
|---|---|
| `{"cmd":"ping"}` | `{"ok":true}` |
| `{"cmd":"meta"}` | `{"ok":true,"schema":"1","etag":"...","count":"6291","built_at":"..."}` |
| `{"cmd":"facets"}` | `{"ok":true,"total":6291,"categories":[{"value","count"}...],"kinds":[...]}` |
| `{"cmd":"installed","ids":[...]}` | `{"ok":true}`（替换 `only` 过滤用的运行期集合） |
| `{"cmd":"query","q":"","sort":"relevance","category":"","kind":"","only":false,"offset":0,"limit":60}` | `{"ok":true,"total":107,"offset":0,"took_ms":1,"rows":[{...}]}` |

`sort`：`relevance | stars | newest | updated | name`。搜索是 `instr(lower(haystack), lower(?))`，
relevance = 名称前缀 > 名称包含 > id 包含 > 作者包含，然后星标降序、名称、id。

实测（Apple Silicon）：建索引 174 ms；查询往返 1–7 ms；6291 条、`weather` 107、`Widgets` 1632，与直接读 catalog.json 的结果一致。
