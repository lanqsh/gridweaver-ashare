#!/bin/bash

DB_PATH="${1:-ashare.db}"

if [ ! -f "$DB_PATH" ]; then
    echo "Database file not found: $DB_PATH"
    exit 1
fi

echo "Cleaning runtime data from database: $DB_PATH"

sqlite3 "$DB_PATH" <<EOF
BEGIN IMMEDIATE;

DELETE FROM outbox;
DELETE FROM market_closures;
DELETE FROM quotes;
DELETE FROM requests;
DELETE FROM sessions;
UPDATE strategies SET
  minute='',
  day='',
  doc=json_set(
    json_remove(doc, '$.nearby_alerts', '$.slots'),
    '$.trades', json('[]'),
    '$.history', json('[]'),
    '$.entry_count', 0,
    '$.tp_count', 0,
    '$.orders', json('[]'),
    '$.blocked', json('[]'),
    '$.confirmed', json_extract(doc, '$.config.initial'),
    '$.estimated', json_extract(doc, '$.config.initial'),
    '$.sellable', 0,
    '$.last_price', NULL,
    '$.last_time', '',
    '$.version', 0
  );

COMMIT;
EOF

sqlite3 "$DB_PATH" "VACUUM;"

sqlite3 "$DB_PATH" <<EOF
SELECT 'Users: ' || COUNT(*) FROM users;
SELECT 'Strategies: ' || COUNT(*) FROM strategies;
SELECT 'Trades in strategies: ' || SUM(json_array_length(json_extract(doc, '$.trades'))) FROM strategies;
SELECT 'Sessions: ' || COUNT(*) FROM sessions;
SELECT 'Requests: ' || COUNT(*) FROM requests;
SELECT 'Outbox: ' || COUNT(*) FROM outbox;
SELECT 'Quotes: ' || COUNT(*) FROM quotes;
SELECT 'Market closures: ' || COUNT(*) FROM market_closures;
EOF

echo "Runtime data cleaned"
