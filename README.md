# GridWeaver A-Share

GridWeaver polls Tencent quotes once per minute during weekday trading sessions in Shanghai. It sends grid order suggestions through Bark. Users place orders with their broker, then confirm, correct, or mark simulated fills as missed in the web interface.

The C++17 service and its tests are in [backend](backend/). The Vue 3 frontend is in [web](web/).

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

## Frontend

With Node.js 22.12+ and npm, run `npm --prefix web install` and `npm --prefix web run build`. Copy the contents of `web/dist/` into the Nginx document root, `/usr/share/nginx/gridweaver-ashare/`. Configure Nginx to serve static files at `/` and forward `/api/` to the backend, preserving the full request path.

Serve the web interface and `/api/` through the same HTTPS reverse proxy. The browser fetches the server public key at `/api/wire/key` and uses libsodium to encrypt requests and authenticate responses. After a server restart, a client with a cached key refreshes it on authentication failure. Review the operation before retrying. Sessions use a Secure, HttpOnly cookie.
