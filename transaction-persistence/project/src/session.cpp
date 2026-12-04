#include "session.hpp"
#include "logger.hpp"
#include "iso8583_parser.hpp"
#include "database.hpp"
#include <stdexcept>
#include <string>
#include <algorithm>
#include <unistd.h>
#include <cstdint>
#include <ctime>
#include <limits>
#include <cmath>
#include <optional>
#include <cstdlib>
#include <memory>
#include <string_view>


namespace payment_gateway {

// Maps financial MTIs to their corresponding operation.
static std::string get_operation(const std::string& mti) {
    if (mti == "0100" || mti == "0110") {
        return "AUTHORIZATION";
    }
    if (mti == "0200" || mti == "0210") {
        return "FINANCIAL";
    }
    if (mti == "0220" || mti == "0230") {
        return "ADVICE";
    }
    if (mti == "0420" || mti == "0430") {
        return "REVERSAL";
    }
    return "";
}

// Checks whether the MTI represents a financial request.
static bool is_financial_request(const std::string& mti) {
    return mti == "0100" ||
           mti == "0200" ||
           mti == "0220" ||
           mti == "0420";
}

// Returns a data element value if it is present.
static std::string get_field(const ParsedMessage& message, int de) {
    if (de < 2 || de > 128) {
        return "";
    }
    if (!message.present[de]) {
        return "";
    }
    return message.fields[de];
}

// Converts the transaction amount from text to an integer.
static std::int64_t parse_amount(const std::string& amount) {
    if (amount.size() != 12) {
        throw std::runtime_error("Invalid amount length.");
    }

    if (amount.find_first_not_of("0123456789") != std::string::npos) {
        throw std::runtime_error("Invalid amount format.");
    }

    return std::stoll(amount);
}

// Removes trailing spaces from a merchant reference.
static std::string trim_merchant(std::string merchant) {
    while (!merchant.empty() && merchant.back() == ' ') {
        merchant.pop_back();
    }

    return merchant;
}

// Resolves DE13 (MMDD) to the closest valid calendar date in UTC.
static std::string resolve_transaction_date(const std::string& date) {
    if (date.size() != 4 ||
        date.find_first_not_of("0123456789") != std::string::npos) {
        throw std::runtime_error("Invalid transaction date.");
    }

    int month = std::stoi(date.substr(0, 2));
    int day = std::stoi(date.substr(2, 2));

    std::time_t now = std::time(nullptr);
    std::tm current{};
    gmtime_r(&now, &current);

    double best_distance = std::numeric_limits<double>::max();
    std::string result;

    for (int offset = -1; offset <= 1; ++offset) {
        std::tm candidate{};
        candidate.tm_year = current.tm_year + offset;
        candidate.tm_mon = month - 1;
        candidate.tm_mday = day;

        std::time_t timestamp = timegm(&candidate);

        // Reject invalid calendar dates.
        if (candidate.tm_mon != month - 1 ||
            candidate.tm_mday != day) {
            continue;
        }

        double distance = std::abs(std::difftime(timestamp, now));

        if (distance < best_distance) {
            best_distance = distance;

            char buffer[11];
            std::strftime(buffer, sizeof(buffer), "%Y-%m-%d", &candidate);
            result = buffer;
        }
    }

    if (result.empty()) {
        throw std::runtime_error("Invalid calendar date.");
    }

    return result;
}

// Returns the current UTC timestamp in ISO-8601 format.
static std::string utc_now() {
    std::time_t now = std::time(nullptr);
    std::tm utc{};

    gmtime_r(&now, &utc);

    char buffer[21];
    std::strftime(buffer, sizeof(buffer),
                  "%Y-%m-%dT%H:%M:%SZ", &utc);

    return std::string(buffer);
}


// Persists a financial request without creating duplicate attempts.
static void persist_request(
    Database& db,
    const std::string& stan,
    const std::string& rrn,
    const std::string& transaction_date,
    const std::string& operation,
    const std::optional<std::int64_t>& amount_minor,
    const std::string& currency,
    const std::string& merchant,
    const std::string& timestamp
) {
    auto tx = db.begin_transaction();

    // only if the financial attempt does not exist
    auto stmt = db.prepare(R"SQL(
        INSERT INTO transactions (
            stan,
            rrn,
            transaction_date,
            operation,
            amount_minor,
            currency,
            merchant_ref,
            status,
            created_at
        )
        SELECT
            :stan,
            :rrn,
            :day,
            :operation,
            :amount,
            :currency,
            :merchant,
            'PENDING',
            :created_at
        WHERE NOT EXISTS (
            SELECT 1 FROM transactions
            WHERE stan = :stan
            AND rrn = :rrn
            AND transaction_date = :day
            AND operation = :operation
        )
    )SQL");

    // Bind correlation and business fields.
    stmt.bind(":stan", stan);
    stmt.bind(":rrn", rrn);
    stmt.bind(":day", transaction_date);
    stmt.bind(":operation", operation);
    stmt.bind(":created_at", timestamp);

    // Bind optional fields.
    if (amount_minor.has_value()) {
        stmt.bind(":amount", amount_minor.value());
    }

    if (!currency.empty()) {
        stmt.bind(":currency", currency);
    }

    if (!merchant.empty()) {
        stmt.bind(":merchant", merchant);
    }

    // Execute and commit.
    stmt.step();
    tx.commit();
}


// Provides one SQLite connection per worker thread.
static Database& get_database() {
    static thread_local std::unique_ptr<Database> db;

    if (!db) {
        const char* path = std::getenv("ISO8583_DB_PATH");

        if (!path || *path == '\0') {
            throw DatabaseError("ISO8583_DB_PATH is not configured.");
        }

        db = std::make_unique<Database>(path);
    }

    return *db;
}


// Updates a pending transaction with the authorizer's response.
static void persist_response(
    Database& db,
    const std::string& stan,
    const std::string& rrn,
    const std::string& transaction_date,
    const std::string& operation,
    const std::string& outcome,
    const std::string& timestamp
) {
    if (outcome.empty()) {
        return;
    }

    const std::string status =
        outcome == "00" ? "APPROVED" : "DECLINED";

    auto tx = db.begin_transaction();

    auto stmt = db.prepare(R"SQL(
        UPDATE transactions
        SET status = :status,
            outcome_code = :outcome,
            completed_at = :completed_at
        WHERE stan = :stan
          AND rrn = :rrn
          AND transaction_date = :day
          AND operation = :operation
          AND status = 'PENDING'
    )SQL");

    stmt.bind(":status", status);
    stmt.bind(":outcome", outcome);
    stmt.bind(":completed_at", timestamp);
    stmt.bind(":stan", stan);
    stmt.bind(":rrn", rrn);
    stmt.bind(":day", transaction_date);
    stmt.bind(":operation", operation);

    stmt.step();
    tx.commit();
}



void Session::observe_frames(std::string& pending,const char* data,std::size_t size,const char* direction) {
    constexpr std::size_t header_size=2;
    constexpr std::size_t max_frame_size=65535;
    pending.append(data,size);
    static const Iso8583Parser parser{};
    while(pending.size()>=header_size) {
        const auto b0=static_cast<unsigned char>(pending[0]);
        const auto b1=static_cast<unsigned char>(pending[1]);
        const std::size_t length=(static_cast<std::size_t>(b0)<<8U)|b1;
        if(length==0 || length>max_frame_size){log(std::string(direction)+" invalid frame length");pending.clear();return;}
        if(pending.size()-header_size<length)return;
        const std::string payload=pending.substr(header_size,length);
        try {
            const auto message=parser.parse(payload);
            // DAY 4 TODO: persist request/response business data here.
            // Read ISO8583_DB_PATH (same file across workers), own a per-worker
            // Database, and correlate by STAN + RRN + transaction_date.
            // Never block forwarding on SQLite failure or log sensitive fields.
            const auto count=std::count(message.present.begin(),message.present.end(),true);
            log(std::string(direction)+" ISO8583 MTI="+message.mti+" fields="+std::to_string(count));

            const std::string operation = get_operation(message.mti);

            if (!operation.empty()) {
                const std::string stan = get_field(message, 11);
                const std::string rrn = get_field(message, 37);
                const std::string date = get_field(message, 13);
                const std::string amount = get_field(message, 4);
                const std::string currency = get_field(message, 49);
                const std::string merchant = trim_merchant(get_field(message, 42));
                const std::string outcome = get_field(message, 39);

                // Validate required correlation fields.
                if (stan.empty() || rrn.empty() || date.empty()) {
                    throw std::runtime_error("Missing correlation fields.");
                }

                const std::string transaction_date =
                    resolve_transaction_date(date);

                const std::string timestamp = utc_now();

                const bool is_request = is_financial_request(message.mti);

                // Convert the amount if present.
                std::optional<std::int64_t> amount_minor;

                if (!amount.empty()) {
                    amount_minor = parse_amount(amount);
                }

                Database& db = get_database();

                if (is_request && std::string_view(direction) == "request") {
                    persist_request(
                        db,
                        stan,
                        rrn,
                        transaction_date,
                        operation,
                        amount_minor,
                        currency,
                        merchant,
                        timestamp
                    );
                } else if (!is_request && std::string_view(direction) == "response") {
                    persist_response(
                        db,
                        stan,
                        rrn,
                        transaction_date,
                        operation,
                        outcome,
                        timestamp
                    );
                }
            }

            
        } catch(const ParseError& error) {log(std::string(direction)+" unparsed ISO8583 frame: "+error.what());}
        catch (const std::exception&) {
            log("Financial event processing failed.");
        }
        pending.erase(0,header_size+length);
    }
}
Session::Session(asio::io_context& io,tcp::endpoint destination)
    : client_(io),authorizer_(io),destination_(destination) {}
tcp::socket& Session::client(){return client_;}
void Session::start() {
    boost::system::error_code error;
    authorizer_.connect(destination_,error);
    if(error){log("Authorizer connection failed: "+error.message());stop();return;}
    read_client();read_authorizer();
}
void Session::read_client() {
    auto self=shared_from_this();
    client_.async_read_some(asio::buffer(to_authorizer_),[self](const boost::system::error_code& error,std::size_t bytes){
        if(self->stopped_)return;
        if(error==asio::error::eof){self->client_eof_=true;self->half_close(self->authorizer_);self->finish_if_done();}
        else if(error){self->stop();}
        else {
            self->observe_frames(self->pending_requests_,self->to_authorizer_.data(),bytes,"request");
            asio::async_write(self->authorizer_,asio::buffer(self->to_authorizer_.data(),bytes),[self](const boost::system::error_code& write_error,std::size_t){
                if(write_error)self->stop();
                else if(!self->stopped_)self->read_client();
            });
        }
    });
}
void Session::read_authorizer() {
    auto self=shared_from_this();
    authorizer_.async_read_some(asio::buffer(to_client_),[self](const boost::system::error_code& error,std::size_t bytes){
        if(self->stopped_)return;
        if(error==asio::error::eof){self->authorizer_eof_=true;self->half_close(self->client_);self->finish_if_done();}
        else if(error){self->stop();}
        else {
            self->observe_frames(self->pending_responses_,self->to_client_.data(),bytes,"response");
            asio::async_write(self->client_,asio::buffer(self->to_client_.data(),bytes),[self](const boost::system::error_code& write_error,std::size_t){
                if(write_error)self->stop();
                else if(!self->stopped_)self->read_authorizer();
            });
        }
    });
}
void Session::half_close(tcp::socket& socket) {
    boost::system::error_code ignored;
    socket.shutdown(tcp::socket::shutdown_send,ignored);
}
void Session::finish_if_done(){if(client_eof_ && authorizer_eof_)stop();}
void Session::stop(){
    if(stopped_)return;
    stopped_=true;
    boost::system::error_code ignored;
    client_.close(ignored);
    authorizer_.close(ignored);
}
void serve_client(tcp::socket::native_handle_type fd,tcp::endpoint destination){
    try {
        asio::io_context io;
        auto session=std::make_shared<Session>(io,destination);
        boost::system::error_code error;
        session->client().assign(tcp::v4(),fd,error);
        if(error){::close(fd);throw std::runtime_error("Socket assignment: "+error.message());}
        session->start();io.run();
    }catch(const std::exception& error){log(std::string("Session failure: ")+error.what());}
}
}
