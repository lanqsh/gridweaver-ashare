#!/bin/bash

DB_PATH="${1:-ashare.db}"

echo "Full database reset: $DB_PATH"
echo "WARNING: This will delete ALL data including users and strategies!"
read -p "Are you sure? (yes/no): " confirm

if [ "$confirm" != "yes" ]; then
    echo "Cancelled"
    exit 0
fi

rm -f "$DB_PATH"
echo "Database deleted. It will be recreated on next server start."
