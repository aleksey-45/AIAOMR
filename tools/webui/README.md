# AIAOMR WebUI（演示用）

极简 Node.js 页面：上传贝斯谱和其他有音高乐谱图片（不含打击乐/鼓谱）→ 调用本机 CLI → 下载 Guitar Pro 7/8 `.gp`。无第三方依赖。

## 启动

先构建 CLI（`build/ninja/src/cli/aiaomr.exe` 存在即可），然后：

```powershell
node tools/webui/server.mjs
# 打开 http://127.0.0.1:8787
```

可选环境变量：

- `PORT`：端口，默认 `8787`
- `AIAOMR_EXE`：CLI 路径，默认 `build/ninja/src/cli/aiaomr.exe`

## 功能

- 多图上传 + 浏览器内预览（FileReader）
- P（扫描页）/ V（视频帧）切换；V 自动带 `--stitch-domain ordered_sequence`
- 生成后显示 `measures/bytes/incomplete_beats/lossy`，并提供 `.gp` 下载（服务路由 `/api/gp/<job>`）
- 中间产物在 `build/tmp/webui/<job>/`，服务退出时可清理

## 文件

- `server.mjs`：HTTP 服务 + 调用 CLI（内置 `http/child_process/fs`）
- `public/index.html`：单页 UI（拖拽、预览、状态、下载）
