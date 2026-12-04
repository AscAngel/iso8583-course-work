#include "database.hpp"
#include <cctype>
#include <climits>
#include <iostream>

#include <utility>

namespace payment_gateway {

// Opens a SQLite connection, sets a busy timeout,
// and releases resources if initialization fails.
Database::Database(const std::string& filename) {
    // TODO: sqlite3_open_v2(), busy_timeout, connection failure cleanup.
    // A connection must belong to one worker. Initialize WAL once for file DB.

    
    int rc = sqlite3_open_v2(filename.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
    if(rc != SQLITE_OK) {
        std::string error_message = db_ ? sqlite3_errmsg(db_) : "Unable to open database";
        if (db_ != nullptr) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        throw DatabaseError("Failed to open database: " + error_message);
    }

    rc = sqlite3_busy_timeout(db_, 1000); // Set busy timeout to 1000 milliseconds (1 second)

    if(rc != SQLITE_OK) {
        std::string error_message = sqlite3_errmsg(db_);
        sqlite3_close(db_);
        db_ = nullptr;
        throw DatabaseError("Failed to set busy timeout: " + error_message);
    }
    
}

// Automatically closes the database connection
// when the object is destroyed.
Database::~Database() noexcept {
    // TODO: close the owned connection; ensure all statements finalized first.

    if(db_ != nullptr) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

// Prepares a single SQL statement without executing it.
// Rejects empty, invalid, or additional SQL statements.
Statement Database::prepare(const std::string& sql) {
    // TODO: sqlite3_prepare_v2; reject trailing SQL beyond one statement.

    if (sql.find('\0') != std::string::npos) {
        throw DatabaseError("SQL contains a null character");
    }
    
    sqlite3_stmt* stmt = nullptr; // pointer to the prepared statement
    const char* tail = nullptr; // pointer to the unused portion of the SQL string

    int rc = sqlite3_prepare_v2(
        db_, //connection
        sql.c_str(),  //query
        -1, // read until the first null terminator
        &stmt, // output parameter for the prepared statement
        &tail // output parameter for the unused portion of the SQL string
    );

    if(rc != SQLITE_OK) {
        std::string error_message = sqlite3_errmsg(db_);
        sqlite3_finalize(stmt); // Finalize the statement to avoid memory leaks 
        throw DatabaseError("Failed to prepare statement: " + error_message);
    }

    if(stmt == nullptr) {
        throw DatabaseError("Failed to prepare statement: No statement was prepared.");
    }

    while(tail && *tail != '\0') {
        if (!std::isspace(static_cast<unsigned char>(*tail))) {
            sqlite3_finalize(stmt); // Finalize the statement to avoid memory leaks
            throw DatabaseError("Trailing SQL beyond one statement is not allowed.");
        }
        ++tail;
    }

    return Statement(stmt);


}


// Executes application-controlled SQL directly
// and handles SQLite errors.
void Database::execute_trusted(const std::string& sql) {
    // TODO: sqlite3_exec; for fixed, application-controlled SQL only.
    
    if (sql.find('\0') != std::string::npos) {
        throw DatabaseError("SQL contains a null character");
    }

    char *error = nullptr;
    int rc = sqlite3_exec(
        db_, // connection
        sql.c_str(), // SQL statement
        nullptr, // callback function (not used)
        nullptr, // user data for the callback (not used)
        &error // pointer to error message
    );

    if (rc != SQLITE_OK) {
        std::string error_message = error ? error : sqlite3_errmsg(db_);
        sqlite3_free(error); // Free the error message allocated by SQLite
        throw DatabaseError("Failed to execute trusted SQL: " + error_message);
    }
}

// Creates and returns a new SQL transaction.
Transaction Database::begin_transaction() {
    // TODO: BEGIN IMMEDIATE; construct a rollback-on-destruction guard.
    return Transaction(*this);
}


// Returns the row ID of the most recent successful insert.
std::int64_t Database::last_insert_id() const {
    // TODO: sqlite3_last_insert_rowid.
    return sqlite3_last_insert_rowid(db_);
}


// Returns the number of rows affected by the last write operation.
int Database::changes() const {
    // TODO: sqlite3_changes.
    return sqlite3_changes(db_);
}


// Takes ownership of an existing prepared SQLite statement.
Statement::Statement(sqlite3_stmt* statement) noexcept : statement_(statement) {}

// Releases the prepared statement when the object
// is destroyed, preventing resource leaks.
Statement::~Statement() noexcept {
    // TODO: sqlite3_finalize(statement_). Must not throw.

    if (statement_ != nullptr) {
        sqlite3_finalize(statement_);
        statement_ = nullptr;
    }

}

// Transfers statement ownership to the new object
// and sets the original pointer to nullptr.
Statement::Statement(Statement&& other) noexcept : statement_(other.statement_) {
    other.statement_ = nullptr;
}

// Releases the current statement and transfers ownership
// from another object, preventing double finalization.
Statement& Statement::operator=(Statement&& other) noexcept {
    // TODO: finalize currently owned statement before taking other's pointer.
    if (this != &other) { 
        sqlite3_finalize(statement_); // Finalize the currently owned statement
        statement_ = other.statement_; // Take ownership of the other's statement
        other.statement_ = nullptr; //Set nullptr to the other's statement to avoid double finalization
    }
    return *this;
}

// Binds an integer value to a SQL parameter by index.
void Statement::bind(int index, std::int64_t value) {
    // TODO: sqlite3_bind_int64; validate index and return code.
    
    if(!statement_) {
        throw DatabaseError("Statement is not prepared.");
    }

    if(index < 1 || index > sqlite3_bind_parameter_count(statement_)) {
        throw DatabaseError("Index out of range for binding.");
    }

    int rc = sqlite3_bind_int64(
        statement_, 
        index, 
        value
    );

    if(rc != SQLITE_OK) {
        throw DatabaseError("Failed to bind int64 value: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
    }
}


// Binds a text value to a SQL parameter and lets SQLite copy it.
void Statement::bind(int index, std::string_view value) {
    // TODO: sqlite3_bind_text(..., SQLITE_TRANSIENT), length check.
    
    if(!statement_) {
        throw DatabaseError("Statement is not prepared.");
    }

    if(index < 1 || index > sqlite3_bind_parameter_count(statement_)) {
        throw DatabaseError("Index out of range for binding.");
    }

    if(value.size() > static_cast<std::size_t>(INT_MAX)) {
        throw DatabaseError("String value is too long to bind.");
    }
    
    int rc = sqlite3_bind_text(
        statement_,
        index,
        value.empty() ? "" : value.data(),
        static_cast<int>(value.size()),
        SQLITE_TRANSIENT
    );

    if(rc != SQLITE_OK) {
        throw DatabaseError("Failed to bind text value: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
    }

}



// Binds a SQL NULL value to a parameter by index.
void Statement::bind_null(int index) {
    // TODO: sqlite3_bind_null.

    if(!statement_) {
        throw DatabaseError("Statement is not prepared.");
    }

    if(index < 1 || index > sqlite3_bind_parameter_count(statement_)) {
        throw DatabaseError("Index out of range for binding.");
    }

    int rc = sqlite3_bind_null(
        statement_, 
        index
    );

    if(rc != SQLITE_OK) {
        throw DatabaseError("Failed to bind NULL value: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
    }

}

// Binds an integer value to a SQL parameter by name.
void Statement::bind(std::string_view name, std::int64_t value) {
    // TODO: sqlite3_bind_parameter_index; reuse typed positional overload.
    
    if (name.find('\0') != std::string_view::npos) {
        throw DatabaseError("Parameter name contains a null character.");
    }
    
    if(!statement_) {
        throw DatabaseError("Statement is not prepared.");
    }

    std::string parameter_name(name); 
    int index = sqlite3_bind_parameter_index(
        statement_, 
        parameter_name.c_str()
    );
    
    if(index == 0) { // Parameter not found = 0
        throw DatabaseError("Unknown parameter name: " + parameter_name);
    }

    bind(index, value); // Reuse the positional overload for binding

}


// Binds a text value to a SQL parameter by name.
void Statement::bind(std::string_view name, std::string_view value) {
    // TODO: sqlite3_bind_parameter_index; reuse typed positional overload.

    if (name.find('\0') != std::string_view::npos) {
        throw DatabaseError("Parameter name contains a null character.");
    }
    
    if(!statement_) {
        throw DatabaseError("Statement is not prepared.");
    }
    
    std::string parameter_name(name);
    int index = sqlite3_bind_parameter_index(
        statement_,
        parameter_name.c_str()
    );

    if(index == 0) { // Parameter not found = 0
        throw DatabaseError("Unknown parameter name: " + parameter_name);
    }

    bind(index, value); // Reuse the positional overload for binding

}


// Executes or advances a SQL statement and returns true
// when a result row is available.
bool Statement::step() {
    // TODO: sqlite3_step: SQLITE_ROW/SQLITE_DONE/errors.
    
    if(!statement_) {
        throw DatabaseError("Statement is not prepared.");
    }

    int rc = sqlite3_step(statement_);

    if(rc == SQLITE_ROW) {
        return true; // There is a row of data available
    } else if(rc == SQLITE_DONE) {
        return false; // No more rows, statement execution is complete
    } else {
        throw DatabaseError("Failed to step through statement: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
    }

}

// Reads an integer value from the current result row.
std::int64_t Statement::column_int64(int column) const {
    if(!statement_) {
        throw DatabaseError("Statement is not prepared.");
    }

    if(column < 0 || column >= sqlite3_column_count(statement_)) {
        throw DatabaseError("Column index out of range.");
    }

    if (sqlite3_data_count(statement_) == 0) {
        throw DatabaseError("No result row available.");
    }

    return sqlite3_column_int64(statement_, column);


}

// Reads a text value from the current result row.
std::string Statement::column_text(int column) const {
    if(!statement_) {
        throw DatabaseError("Statement is not prepared.");
    }

    if(column < 0 || column >= sqlite3_column_count(statement_)) {
        throw DatabaseError("Column index out of range.");
    }

    if (sqlite3_data_count(statement_) == 0) {
        throw DatabaseError("No result row available.");
    }

    const unsigned char* text = sqlite3_column_text(statement_, column);

    if (text == nullptr) {
        return std::string(); // Return an empty string if the column is NULL
    }
    int length = sqlite3_column_bytes(statement_, column); // Get the length of the text in bytes

    return std::string(reinterpret_cast<const char*>(text), length);    
}


// Checks whether a column contains a SQL NULL value.
bool Statement::column_is_null(int column) const {
    
    if(!statement_) {
        throw DatabaseError("Statement is not prepared.");
    }

    if(column < 0 || column >= sqlite3_column_count(statement_)) {
        throw DatabaseError("Column index out of range.");
    }

    if (sqlite3_data_count(statement_) == 0) {
        throw DatabaseError("No result row available.");
    }

    return sqlite3_column_type(statement_, column) == SQLITE_NULL;

}

// Resets the statement and clears its bound parameters for reuse.
void Statement::reset() {
    // TODO: sqlite3_reset + sqlite3_clear_bindings; check errors.
    if(!statement_) {
        throw DatabaseError("Statement is not prepared.");
    }

    int rc = sqlite3_reset(statement_);
    if (rc != SQLITE_OK) {
        throw DatabaseError("Failed to reset statement: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
    }

    rc = sqlite3_clear_bindings(statement_);
    if (rc != SQLITE_OK) {
        throw DatabaseError("Failed to clear statement bindings: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
    }


}



// Starts a SQL transaction and marks it as active.
Transaction::Transaction(Database& database) 
: database_(&database), active_(false) {

    database_->execute_trusted("BEGIN IMMEDIATE");
    active_ = true;
}

// Automatically rolls back an active transaction on destruction.
Transaction::~Transaction() noexcept {
    // TODO: ROLLBACK if active_ (must not throw; log safely if necessary).

    if(active_ && database_) {
        try {
            rollback();
        } catch (const std::exception& e) {
            // Log the error safely without throwing
            // For example, you could log to a file or standard error
            std::cerr << "Error during transaction rollback in destructor: " << e.what() << std::endl;
        }
    }
}

// Transfers transaction ownership to a new object.
Transaction::Transaction(Transaction&& other) noexcept
    : database_(other.database_), active_(other.active_) {
    other.database_ = nullptr; 
    other.active_ = false;
}

// Rolls back the current transaction and transfers ownership from another object.
Transaction& Transaction::operator=(Transaction&& other) noexcept {
    // TODO: rollback own active transaction before taking ownership.
    if (this != &other) {
        if(active_ && database_) {
            try {
                rollback();
            } catch (...) {
                // Preserve the current transaction if rollback fails.
                return *this;
            }
        }
        database_ = other.database_; 
        active_ = other.active_;

        other.database_ = nullptr; 
        other.active_ = false;
    }
    return *this;
}

// Commits the active transaction and marks it as inactive.
void Transaction::commit() {
    // TODO: COMMIT; mark inactive only after successful commit.
    
    if(!database_ || !active_) {
        throw DatabaseError("No active transaction to commit.");
    }

    database_ -> execute_trusted("COMMIT");
    active_ = false;
}


// Rolls back the active transaction and marks it as inactive.
void Transaction::rollback() {
    // TODO: ROLLBACK; mark inactive after successful rollback.
    
    if(!database_ || !active_) {
        throw DatabaseError("No active transaction to rollback.");
    }

    database_ -> execute_trusted("ROLLBACK");
    active_ = false;
}

} // namespace payment_gateway
