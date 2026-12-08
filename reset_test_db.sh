#!/bin/bash

DB_PATH="${1:-ashare.db}"

if [ ! -f "$DB_PATH" ]; then
    echo "Database file not found: $DB_PATH"
    exit 1
fi

echo "Resetting test data in database: $DB_PATH"

sqlite3 "$DB_PATH" <<EOF
BEGIN IMMEDIATE;

DELETE FROM outbox;
DELETE FROM market_closures;
DELETE FROM quotes;
DELETE FROM requests;
UPDATE strategies SET minute='', day='';
DELETE FROM strategies WHERE id NOT IN (SELECT DISTINCT sid FROM requests);

COMMIT;
EOF

sqlite3 "$DB_PATH" "VACUUM;"

sqlite3 "$DB_PATH" <<EOF
SELECT 'Remaining users: ' || COUNT(*) FROM users;
SELECT 'Remaining strategies: ' || COUNT(*) FROM strategies;
SELECT 'Remaining outbox: ' || COUNT(*) FROM outbox;
SELECT 'Remaining quotes: ' || COUNT(*) FROM quotes;
EOF

echo "Database reset completed"
