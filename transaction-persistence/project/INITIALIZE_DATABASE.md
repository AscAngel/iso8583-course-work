### Database Initialization

To initialize an empty SQLite database, run the following command from the project directory:

```bash
python3 tools/init_database.py --db /tmp/day04-transactions.sqlite
```

Configure the database path used by the gateway:

```bash
export ISO8583_DB_PATH=/tmp/day04-transactions.sqlite
```

To inspect the stored transactions:

```bash
sqlite3 /tmp/day04-transactions.sqlite "SELECT * FROM transactions;"
```

Each worker uses its own SQLite connection while sharing the same database file.


### Running Public Tests

To build the project and run all public automated tests, execute:

```bash
bash tools/run_public_tests.sh
```

This script automatically builds the project, runs the parser tests, verifies gateway integration, and executes the six public persistence scenarios.

The persistence tests automatically initialize their own temporary SQLite databases.

**Results:** All 6/6 public persistence scenarios passed successfully.