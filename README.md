# GridWeaver A-Share · A 股网格交易助手

[中文](#中文) · [English](#english)

## 中文

GridWeaver 在上海时间周一至周五的交易时段内，每分钟获取一次腾讯行情，通过 Bark 推送网格挂单建议。**实际下单需要你在券商端完成。** 请对照券商成交记录，在网页上确认或修正模拟成交，未成交的标记为错过。

### 网格与提醒

- 每格股数须为 100 的整数倍。首个有效报价启动网格。此后每次收到报价，系统先检查上一轮挂单，再在设定价格区间内，分别给出现价下方最多 N 档买单和上方最多 N 档止盈单。
- 初始持仓可卖出，当天买入的股票从下一交易日起可卖出。
- 如果当前网格上方有有效止盈价，且预计持仓低于 `2 × N × 每格股数`，系统会建议按市价买入 N 格，并按当前报价记录模拟成交。每次报价最多触发一次补仓。
- 每个策略在交易日首个有效报价到达时推送开盘摘要，列出报价上下 10% 范围内的挂单（含边界）。没有符合条件的挂单时也会通知。

### 云主机部署

以下命令从云主机上的仓库根目录执行。示例假设 Nginx 和后端在同一台主机。请将 `example.com` 替换为自己的域名。

#### 后端

[后端](backend/) 需要 CMake 3.20+、C++17 编译器、pkg-config，以及 SQLite 3.38+、OpenSSL、libcurl、libsodium 1.0.15+ 和 nlohmann/json 3.9+ 的开发包。

```bash
cmake -S backend -B build
cmake --build build --target ashare
```

仅在首次部署时创建配置文件，以免覆盖已有配置。

```bash
install -m 600 backend/server.properties.example server.properties
```

1. 编辑 `server.properties`，每行填写一个不带引号的 `key=value`。将 `default_password` 设置为 8 至 256 字节的独立密码。首次启动成功后可清空该值。
2. 在配置文件所在目录执行 `./build/ashare`，无需参数。相对路径均以工作目录为准。使用 systemd 时，将 `WorkingDirectory` 设为该目录。
3. API 默认监听 `127.0.0.1:8090`。若 Nginx 位于另一台云主机，将 `host` 和下方 `proxy_pass` 中的地址改为后端的内网 IP。

升级前移除旧配置中的 `web_root`。从 `ashare.json` 迁移时保留 `host`，将 `port`、`database`、`admin_password` 分别改为 `http_port`、`db_path`、`default_password`。

后端同时写入终端和日志文件。默认日志级别为 `debug`，文件为 `gridweaver-ashare.log`。示例配置使用 `info` 和 `default.log`。通过 `log_level` 和 `log_file` 修改后重启后端。文件超过 100 MiB 时轮转，上一份保留为 `.0` 文件。

#### 前端与 HTTPS

[前端](web/) 使用 Vue 3。云主机需要 Node.js 22.12+ 和 npm。将构建产物复制到 Nginx 站点根目录，确保 `index.html` 直接位于该目录下。

```bash
npm --prefix web install --include=dev
npm --prefix web run build
sudo install -d -m 755 /usr/share/nginx/gridweaver-ashare
sudo cp -a web/dist/. /usr/share/nginx/gridweaver-ashare/
test -f /usr/share/nginx/gridweaver-ashare/index.html
```

若分机部署，先将 `web/dist/` 传到 Nginx 主机，再执行发布步骤。生产环境由 Nginx 提供静态文件，无需常驻 Node.js 或 Vite。仅更新静态文件时无需重载 Nginx。

将下方的 [Nginx 配置](#nginx) 放入 HTTPS 站点的 `server` 块。`proxy_pass` 地址末尾不要加斜杠，以保留 `/api/` 前缀。修改配置后检查并重载。

```bash
sudo nginx -t && sudo systemctl reload nginx
curl -fsS https://example.com/api/wire/key
```

确认响应包含 `publicKey`，并打开 `https://example.com/` 检查登录页。网页与 API 使用同一 HTTPS 源。浏览器使用 libsodium 加密请求并验证响应。后端重启后，客户端若因缓存密钥验证失败，会刷新密钥。重试前请先核对操作结果。会话 Cookie 启用 `Secure` 和 `HttpOnly`。

## English

GridWeaver polls Tencent quotes once per minute during weekday trading sessions in Shanghai. It sends grid order suggestions through Bark. Users place orders with their broker, then confirm, correct, or mark simulated fills as missed in the web interface.

The C++17 service is in [backend](backend/). The Vue 3 frontend is in [web](web/).

### Grid and notifications

The first valid quote starts the grid. Each new quote checks the previous orders, then places up to N entry levels below the current price and N take-profit levels above it within the configured bounds. Initial holdings are available to sell. Purchases become sellable on the next trading day. When there is a valid TP above the current grid level and estimated holdings are below twice N times the shares per level, one market buy of N levels is suggested and recorded as simulated at the quote price. Confirm the actual fill or mark it missed. Each quote can generate at most one replenishment.

Enter shares per level directly in multiples of 100. Each strategy sends a Bark opening summary on its first valid quote of the trading day. It lists orders priced within 10% above or below that quote, including both endpoints, and reports when none qualify.

### Cloud deployment

Run the commands from the repository root on the cloud host. The example assumes Nginx and the backend share a host. Replace `example.com` with your domain.

#### Backend

Install CMake 3.20+, a C++17 compiler, pkg-config, and development packages for SQLite 3.38+, OpenSSL, libcurl, libsodium 1.0.15+, and nlohmann/json 3.9+. From the repository root, run:

```bash
cmake -S backend -B build
cmake --build build --target ashare
```

Only create the configuration file on the first deployment. This command overwrites existing settings.

```bash
install -m 600 backend/server.properties.example server.properties
```

Copy the example only during initial setup. Edit `server.properties`, set `default_password` to a unique password (8 to 256 bytes), then run `./build/ashare` with no arguments. After the first successful launch you can clear `default_password`. The service reads its configuration and resolves relative paths from its working directory. For systemd, set `WorkingDirectory` to that directory.

Remove `web_root` from older properties files before upgrading. When migrating from `ashare.json`, keep `host` and map `port`, `database`, and `admin_password` to `http_port`, `db_path`, and `default_password`. Use one unquoted `key=value` pair per line.

The API listens on `127.0.0.1:8090` by default. When Nginx runs on another machine, bind `host` to the backend's private IP and point the Nginx upstream at that address.

During debugging, the backend logs to the terminal and to `gridweaver-ashare.log` in its working directory. Set `log_level` (default `debug`) and `log_file` in `server.properties` to change verbosity and the file path. When the log exceeds 100 MiB, the logger rotates it and keeps the previous file with a `.0` suffix.

`log_level` sets the minimum severity. Use `trace` for individual accepted quotes, `debug` for HTTP requests and poll cycles, or `info` (the example configuration) for notification deliveries and higher-severity events. `notice` records listener lifecycle, strategy changes and fills. `warning` covers rejected requests, quote failures and delivery retries. `error` covers server and worker failures, and `fatal` covers failures that terminate the process. Restart the backend after changing the configuration.

#### Frontend and HTTPS

Install Node.js 22.12+ and npm on the cloud host. Build the Vue frontend from the repository root.

```bash
npm --prefix web install --include=dev
npm --prefix web run build
```

Vite writes the production entry page to `web/dist/index.html` and its JavaScript and CSS to `web/dist/assets/`.

### Publish to Nginx

On the Nginx host, run these commands from the repository root. If you built on a different machine, transfer the generated `web/dist/` directory to the Nginx host first and run the commands from the directory containing `web/`.

```bash
sudo install -d -m 755 /usr/share/nginx/gridweaver-ashare
sudo cp -a web/dist/. /usr/share/nginx/gridweaver-ashare/
test -f /usr/share/nginx/gridweaver-ashare/index.html
```

The `/.` copies the **contents** of `dist` so that `index.html` sits directly under the document root. Nginx serves these files; production does not require a running Vite or Node.js process.

#### Nginx

Add these directives to the HTTPS `server` block for `example.com`.

```nginx
root /usr/share/nginx/gridweaver-ashare;
index index.html;

location / {
    try_files $uri $uri/ /index.html;
}

location /api/ {
    proxy_pass http://127.0.0.1:8090;
    proxy_set_header Host $http_host;
    proxy_set_header X-Forwarded-Proto $scheme;
}
```

If the backend is on another machine, replace `127.0.0.1` with its private address. Keep the upstream URL without a trailing slash to preserve `/api/` in the forwarded path. After changing the Nginx configuration, validate it and reload:

```bash
sudo nginx -t && sudo systemctl reload nginx
```

Open `https://example.com/` and confirm the login page loads. Run `curl -fsS https://example.com/api/wire/key` and check that the response contains `publicKey`. For later frontend releases, repeat the dependency, build, and copy steps. Replacing static files does not require an Nginx reload.

Serve the web interface and `/api/` through the same HTTPS reverse proxy. The browser fetches the server public key at `/api/wire/key` and uses libsodium to encrypt requests and authenticate responses. After a server restart, a client with a cached key refreshes it on authentication failure. Review the operation before retrying. Sessions use a Secure, HttpOnly cookie.
