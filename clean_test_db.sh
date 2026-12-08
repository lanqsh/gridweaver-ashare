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
UPDATE strategies SET minute='', day='';

COMMIT;
EOF

sqlite3 "$DB_PATH" "VACUUM;"

sqlite3 "$DB_PATH" <<EOF
SELECT 'Users: ' || COUNT(*) FROM users;
SELECT 'Strategies: ' || COUNT(*) FROM strategies;
SELECT 'Trades in strategies: ' || SUM(json_array_length(json_extract(doc, '$.trades'))) FROM strategies;
EOF

echo "Runtime data cleaned"
