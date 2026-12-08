# Test Database Management

## Clean Runtime Data (Keep Users/Strategies)
```bash
./clean_test_db.sh [ashare.db]
```
- Clears: outbox, market_closures, quotes
- Resets: strategies.minute, strategies.day
- Keeps: users, strategies, trades history

## Reset Test Data (Keep Users)
```bash
./reset_test_db.sh [ashare.db]
```
- Clears: outbox, market_closures, quotes, requests
- Resets: strategies.minute, strategies.day
- Removes: strategies without confirmed trades
- Keeps: users, strategies with trade history

## Full Reset (Delete Everything)
```bash
./reset_full_db.sh [ashare.db]
```
- Deletes entire database file
- Database recreated on next server start
- Requires confirmation

## Manual SQLite Commands

### View current state
```bash
sqlite3 ashare.db "SELECT * FROM strategies"
sqlite3 ashare.db "SELECT COUNT(*) FROM outbox"
sqlite3 ashare.db "SELECT * FROM quotes ORDER BY minute DESC LIMIT 10"
```

### Clear specific table
```bash
sqlite3 ashare.db "DELETE FROM outbox; VACUUM;"
sqlite3 ashare.db "DELETE FROM quotes WHERE minute < '202612080000'; VACUUM;"
```

### Reset strategy state
```bash
sqlite3 ashare.db "UPDATE strategies SET minute='', day=''; VACUUM;"
```

### View strategy details
```bash
sqlite3 ashare.db "SELECT id, json_extract(doc, '$.config.symbol'), json_extract(doc, '$.confirmed'), json_extract(doc, '$.estimated') FROM strategies"
```
