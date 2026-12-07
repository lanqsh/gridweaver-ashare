# GridWeaver A-Share

GridWeaver polls Tencent quotes once per minute during weekday trading sessions in Shanghai. It sends grid order suggestions through Bark. Users place orders with their broker, then confirm, correct, or mark simulated fills as missed in the web interface.

The C++17 service and its tests are in [backend](backend/). The Vue 3 frontend is in [web](web/).

The first valid quote starts the grid. Each new quote checks the previous orders, then places up to N entry levels below the current price and N take-profit levels above it within the configured bounds. Initial holdings are available to sell. Purchases become sellable on the next trading day. When there is a valid TP above the current grid level and estimated holdings are below twice N times the shares per level, one market buy of N levels is suggested and recorded as simulated at the quote price. Confirm the actual fill or mark it missed. Each quote can generate at most one replenishment.

Enter shares per level directly in multiples of 100. Each strategy sends a Bark opening summary on its first valid quote of the trading day. It lists orders priced within 10% above or below that quote, including both endpoints, and reports when none qualify.

## Backend

Install CMake 3.20+, a C++17 compiler, pkg-config, and development packages for SQLite 3.38+, OpenSSL, libcurl, libsodium 1.0.15+, and nlohmann/json 3.9+. From the repository root, run:

```bash
cmake -S backend -B build
cmake --build build --target ashare
install -m 600 backend/server.properties.example server.properties
```

Copy the example only during initial setup. Edit `server.properties`, set `default_password` to a unique password (8 to 256 bytes), then run `./build/ashare` with no arguments. After the first successful launch you can clear `default_password`. The service reads its configuration and resolves relative paths from its working directory. For systemd, set `WorkingDirectory` to that directory.

Remove `web_root` from older properties files before upgrading. When migrating from `ashare.json`, keep `host` and map `port`, `database`, and `admin_password` to `http_port`, `db_path`, and `default_password`. Use one unquoted `key=value` pair per line.

The API listens on `127.0.0.1:8090` by default. When Nginx runs on another machine, bind `host` to the backend's private IP and point the Nginx upstream at that address.

During debugging, the backend logs to the terminal and to `gridweaver-ashare.log` in its working directory. Set `log_level` (default `debug`) and `log_file` in `server.properties` to change verbosity and the file path. When the log exceeds 100 MiB, the logger rotates it and keeps the previous file with a `.0` suffix.

`log_level` sets the minimum severity. Use `trace` for individual accepted quotes, `debug` for HTTP requests and poll cycles, or `info` (the example configuration) for notification deliveries and higher-severity events. `notice` records listener lifecycle, strategy changes and fills. `warning` covers rejected requests, quote failures and delivery retries. `error` covers server and worker failures, and `fatal` covers failures that terminate the process. Restart the backend after changing the configuration.

## Frontend

### Install dependencies and build

On the build machine, install Node.js 22.12+ with npm. If you use nvm, run `nvm install 22` and `nvm use 22`.

If your shell is in `gridweaver-ashare/web/` (the directory containing `package.json`), run:

```bash
node --version
npm --version
npm install --include=dev && npm run build
```

If your shell is in the parent directory, `gridweaver-ashare/`, use `--prefix web`:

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

In the HTTPS server block for `lanq.top:9443`, set the document root and route the API separately:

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

Open `https://lanq.top:9443/` and confirm the login page loads. Run `curl -fsS https://lanq.top:9443/api/wire/key` and check that the response contains `publicKey`. For later frontend releases, repeat the dependency, build, and copy steps. Replacing static files does not require an Nginx reload.

Serve the web interface and `/api/` through the same HTTPS reverse proxy. The browser fetches the server public key at `/api/wire/key` and uses libsodium to encrypt requests and authenticate responses. After a server restart, a client with a cached key refreshes it on authentication failure. Review the operation before retrying. Sessions use a Secure, HttpOnly cookie.
