# GridWeaver A-Share

GridWeaver polls Tencent quotes once per minute during weekday trading sessions in Shanghai. It sends grid order suggestions through Bark. Users place orders with their broker, then confirm, correct, or mark simulated fills as missed in the web interface.

The C++17 service and its tests are in [backend](backend/). The Vue 3 frontend is in [web](web/).

## Run on Linux

Install CMake 3.20+, a C++17 compiler, Node.js 22.12+ with npm, pkg-config, and development packages for SQLite 3.38+, OpenSSL, libcurl, libsodium 1.0.15+, and nlohmann/json 3.9+. From the repository root, run:

```bash
npm --prefix web install
npm --prefix web run build
cmake -S backend -B build
cmake --build build --target ashare
./build/ashare
```

Set `ASHARE_ADMIN_PASSWORD` in the environment before the first launch to initialize the `admin` account. The service listens on `127.0.0.1:8090` and stores data in `ashare.sqlite3` by default.

Serve the web interface and `/api/` through the same HTTPS reverse proxy. The browser fetches the server public key at `/api/wire/key` and uses libsodium to encrypt requests and authenticate responses. After a server restart, a client with a cached key refreshes it on authentication failure. Review the operation before retrying. Sessions use a Secure, HttpOnly cookie.
