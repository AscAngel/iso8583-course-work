#include "session.hpp"
#include "logger.hpp"
#include "iso8583_parser.hpp"
#include <stdexcept>
#include <string>
#include <algorithm>
#include <unistd.h>
#include <ctime>
#include <cstdlib>
#include <cstdint>
#include <memory>
#include <stdexcept>


namespace payment_gateway {
namespace {

// Result of a local policy evaluation
struct PolicyResult {
    bool allowed;
    std::string response_code;
    std::string reason;
};

// Validate the amount
static bool is_valid_amount(const std::string& amount) {
    if (amount.size() != 12) {
        return false;
    }

    for (const char c : amount) {
        if (c < '0' || c > '9') {
            return false;
        }
    }

    return amount < "000001000000";
}


// This is for checking the correct syntax of the PAN using Luhn
static bool is_valid_luhn(const std::string& pan) {
    if (pan.empty()) {
        return false;
    }

    int sum = 0;
    bool alternate = false;

    for (auto it = pan.rbegin(); it != pan.rend(); ++it) {
        if (*it < '0' || *it > '9') {
            return false;
        }

        int digit = *it - '0';

        if (alternate) {
            digit *= 2;

            if (digit > 9) {
                digit -= 9;
            }
        }

        sum += digit;
        alternate = !alternate;
    }

    return sum % 10 == 0;
}

std::string now_utc() {
    const auto t=std::time(nullptr);
    std::tm tm{};
    gmtime_r(&t,&tm);
    char buffer[32];
    std::strftime(buffer,sizeof(buffer),"%Y-%m-%dT%H:%M:%SZ",&tm);
    return buffer;
}



std::string transaction_date(const std::string& mmdd) {
    if(mmdd.size()!=4 || mmdd.find_first_not_of("0123456789")!=std::string::npos)
        throw DatabaseError("invalid transaction date");
    const int mm=std::stoi(mmdd.substr(0,2)),dd=std::stoi(mmdd.substr(2,2));
    if(mm<1||mm>12||dd<1||dd>31)throw DatabaseError("invalid transaction date");
    std::time_t current=std::time(nullptr);
    std::tm now{};gmtime_r(&current,&now);
    std::tm candidate=now;
    candidate.tm_mon=mm-1;candidate.tm_mday=dd;
    candidate.tm_hour=12;candidate.tm_min=0;candidate.tm_sec=0;
    candidate.tm_isdst=0;
    std::time_t timestamp=timegm(&candidate);
    if(timestamp>current+15552000) candidate.tm_year-=1;
    else if(timestamp<current-15552000)candidate.tm_year+=1;
    candidate.tm_hour=12;
    timestamp=timegm(&candidate);
    std::tm checked{};gmtime_r(&timestamp,&checked);
    if(checked.tm_mon!=mm-1||checked.tm_mday!=dd)throw DatabaseError("invalid transaction date");
    char result[11];std::strftime(result,sizeof(result),"%Y-%m-%d",&checked);
    return result;
}
std::string right_trim(std::string v) {
    while(!v.empty() && v.back()==' ')v.pop_back();
    return v;
}

// Check if the merchant is authorized in the database
static bool is_valid_merchant(Database& db, const std::string& merchant) {
    if (merchant.empty() || merchant.size() > 15) {
        return false;
    }

    auto query = db.prepare(
        "SELECT 1 FROM authorized_merchants "
        "WHERE merchant_ref = :merchant LIMIT 1"
    );

    query.bind(":merchant", right_trim(merchant));

    return query.step();
}

// Check the local policy for the transaction
static PolicyResult evaluate_policy(Database& db, const ParsedMessage& msg) {
    PolicyResult result{true, "", ""};

    // Check required fields.
    if (!msg.present[2] || !msg.present[4] || !msg.present[42]) {
        result.allowed = false;
        result.response_code = "30";
        result.reason = "Missing required fields";
        return result;
    }

    // Validate transaction amount.
    if (!is_valid_amount(msg.fields[4])) {
        result.allowed = false;
        result.response_code = "61";
        result.reason = "Invalid amount";
        return result;
    }

    // Validate PAN using Luhn.
    if (!is_valid_luhn(msg.fields[2])) {
        result.allowed = false;
        result.response_code = "14";
        result.reason = "Invalid PAN";
        return result;
    }

    // Validate merchant.
    if (!is_valid_merchant(db, msg.fields[42])) {
        result.allowed = false;
        result.response_code = "03";
        result.reason = "Merchant not authorized";
        return result;
    }

    result.reason = "All policy checks passed";
    return result;

}

// Reads the configured upstream timeout.
static int get_upstream_timeout() {
    constexpr int default_timeout = 5000;

    const char* value = std::getenv("ISO8583_UPSTREAM_TIMEOUT_MS");

    if (!value || !*value) {
        return default_timeout;
    }

    try {
        std::size_t pos = 0;
        const std::string text(value);
        const int timeout = std::stoi(text, &pos);

        if (pos != text.size() || timeout <= 0) {
            return default_timeout;
        }

        return timeout;
    } catch (const std::exception&) {
        return default_timeout;
    }
}

// Builds a correlation key for financial messages.
static std::string correlation_key(const ParsedMessage& msg) {
    if (!msg.present[11] ||
        !msg.present[37] ||
        !msg.present[13]) {
        return "";
    }

    std::string operation;

    if (msg.mti == "0100" || msg.mti == "0110") {
        operation = "AUTHORIZATION";
    } else if (msg.mti == "0200" || msg.mti == "0210") {
        operation = "FINANCIAL";
    } else if (msg.mti == "0220" || msg.mti == "0230") {
        operation = "ADVICE";
    } else if (msg.mti == "0420" || msg.mti == "0430") {
        operation = "REVERSAL";
    } else {
        return "";
    }

    return msg.fields[11] + "|" +
           msg.fields[37] + "|" +
           msg.fields[13] + "|" +
           operation;
}
}
void Session::record_transaction(const ParsedMessage& msg, const char* direction) {
    if(!database_)return;
    static constexpr struct {const char* req;const char* response;const char* op;} types[]={
        {"0100","0110","AUTHORIZATION"},
        {"0200","0210","FINANCIAL"},
        {"0220","0230","ADVICE"},
        {"0420","0430","REVERSAL"}
    };
    const bool is_request=std::string(direction)=="request";
    const char* operation=nullptr;
    for(const auto& type:types){
        if(msg.mti==(is_request?type.req:type.response)) {operation=type.op;break;}
    }
    if(!operation)return;
    if(!msg.present[11]||!msg.present[37]||!msg.present[13])return;
    const std::string& stan=msg.fields[11];
    const std::string& rrn=msg.fields[37];
    const std::string day=transaction_date(msg.fields[13]);
    auto tx=database_->begin_transaction();
    if(is_request){
        auto existing=database_->prepare(
            "SELECT id FROM transactions WHERE stan=:stan AND rrn=:rrn "
            "AND transaction_date=:day AND operation=:operation LIMIT 1");
        existing.bind(":stan",std::string_view(stan));
        existing.bind(":rrn",std::string_view(rrn));
        existing.bind(":day",std::string_view(day));
        existing.bind(":operation",std::string_view(operation));
        if(existing.step()) {tx.commit();return;}
        if(!msg.present[4])return;
        const auto amount=static_cast<std::int64_t>(std::stoll(msg.fields[4]));
        auto insert=database_->prepare(
            "INSERT INTO transactions(stan,rrn,transaction_date,cardholder_ref,merchant_ref,"
            "operation,amount_minor,currency,status,outcome_code,created_at,completed_at) "
            "VALUES(:stan,:rrn,:day,NULL,:merchant,:op,:amount,:currency,'PENDING',NULL,:created,NULL)");
        insert.bind(":stan",std::string_view(stan));
        insert.bind(":rrn",std::string_view(rrn));
        insert.bind(":day",std::string_view(day));
        insert.bind(":merchant",std::string_view(msg.present[42]?right_trim(msg.fields[42]):""));
        insert.bind(":op",std::string_view(operation));
        insert.bind(":amount",amount);
        insert.bind(":currency",std::string_view(msg.present[49]?msg.fields[49]:""));
        const std::string received=now_utc();
        insert.bind(":created",std::string_view(received));
        (void)insert.step();
    } else {
        if(!msg.present[39])return;
        auto update=database_->prepare(
            "UPDATE transactions SET status=:status, outcome_code=:code,completed_at=:completed "
            "WHERE id=(SELECT id FROM transactions WHERE stan=:stan AND rrn=:rrn "
            "AND transaction_date=:day AND operation=:operation ORDER BY id DESC LIMIT 1) "
            "AND status='PENDING'");
        const std::string status=msg.fields[39]=="00"?"APPROVED":"DECLINED";
        update.bind(":status",std::string_view(status));
        update.bind(":code",std::string_view(msg.fields[39]));
        const std::string completed=now_utc();
        update.bind(":completed",std::string_view(completed));
        update.bind(":stan",std::string_view(stan));
        update.bind(":rrn",std::string_view(rrn));
        update.bind(":day",std::string_view(day));
        update.bind(":operation",std::string_view(operation));
        (void)update.step();
    }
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
            try { record_transaction(message,direction); }
            catch(const std::exception& error){log(std::string("Database persistence failed: ")+error.what());}
            const auto count=std::count(message.present.begin(),message.present.end(),true);
            log(std::string(direction)+" ISO8583 MTI="+message.mti+" fields="+std::to_string(count));
        } catch(const ParseError& error) {log(std::string(direction)+" unparsed ISO8583 frame: "+error.what());}
        pending.erase(0,header_size+length);
    }
}
Session::Session(asio::io_context& io,tcp::endpoint destination)
    : client_(io),authorizer_(io),destination_(destination) {
    const char* path=std::getenv("ISO8583_DB_PATH");
    if(path && *path) {
        try {database_=std::make_unique<Database>(path);}
        catch(const std::exception& error){log(std::string("Database unavailable: ")+error.what());}
    }
}
tcp::socket& Session::client(){return client_;}
void Session::start() {
    boost::system::error_code error;
    authorizer_.connect(destination_,error);
    if(error){log("Authorizer connection failed: "+error.message());stop();return;}
    read_client();read_authorizer();
}


// Extracts a complete frame from the pending requests.
bool Session::extract_client_frame(std::string& frame) {
    if (pending_requests_.size() < 2) {
        return false;
    }

    const auto b0 = static_cast<unsigned char>(pending_requests_[0]);
    const auto b1 = static_cast<unsigned char>(pending_requests_[1]);

    const std::size_t length =
        (static_cast<std::size_t>(b0) << 8U) | b1;

    // Reject invalid frame length.
    if (length == 0) {
        throw std::runtime_error("Invalid frame length");
    }

    // Wait until the complete frame is received.
    if (pending_requests_.size() < 2 + length) {
        return false;
    }

    // Extract and remove the complete frame.
    frame = pending_requests_.substr(0, 2 + length);
    pending_requests_.erase(0, 2 + length);

    return true;
}

// Tracks the start time of a forwarded transaction.
void Session::track_upstream_request(
    const ParsedMessage& message
) {
    const std::string key = correlation_key(message);

    if (key.empty()) {
        return;
    }

    upstream_requests_.emplace(key, Clock::now());

    refresh_upstream_timer();
}

// Measures the elapsed time of a forwarded transaction.
void Session::complete_upstream_request(
    const ParsedMessage& message
) {
    const std::string key = correlation_key(message);

    auto it = upstream_requests_.find(key);

    if (it == upstream_requests_.end()) {
        return;
    }

    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            Clock::now() - it->second
        ).count();

    const std::string outcome =
        message.present[39]
            ? message.fields[39]
            : "UNKNOWN";

    log("Upstream round-trip: " +
        std::to_string(elapsed) +
        " ms, outcome=" + outcome);

    upstream_requests_.erase(it);

    refresh_upstream_timer();
}

// Sets the timer to the earliest pending transaction deadline.
void Session::refresh_upstream_timer() {
    upstream_timer_.cancel();

    if (stopped_ || upstream_requests_.empty()) {
        return;
    }

    auto oldest = upstream_requests_.begin()->second;

    for (const auto& entry : upstream_requests_) {
        if (entry.second < oldest) {
            oldest = entry.second;
        }
    }

    const auto timeout =
        std::chrono::milliseconds(get_upstream_timeout());

    upstream_timer_.expires_at(oldest + timeout);

    auto self = shared_from_this();

    upstream_timer_.async_wait(
        [self](const boost::system::error_code& error) {
            if (error || self->stopped_) {
                return;
            }

            log("Upstream timeout: transaction outcome unknown");

            self->stop();
        }
    );
}



// Processes a complete client frame and determines its route.
bool Session::process_client_frame(const std::string& frame, std::string& local_response) {
    local_response.clear();
    const auto started = Clock::now();

    const std::string payload = frame.substr(2);

    static const Iso8583Parser parser{};
    const auto message = parser.parse(payload);

    // Apply policies only to authorization and financial requests.
    if (message.mti != "0100" && message.mti != "0200") {
        record_transaction(message, "request");

        track_upstream_request(message);

        return true;
    }

    // Ensure the database is available.
    if (!database_) {
        throw std::runtime_error("Database unavailable");
    }

    const auto policy_result = evaluate_policy(*database_, message);

    // Record the original transaction attempt.
    record_transaction(message, "request");

    // Forward transactions that pass all policies.
    if (policy_result.allowed) {
        track_upstream_request(message);

        log("Transaction allowed by local policy");

        return true;
    }

    // Build a local ISO 8583 decline response.
    ParsedMessage response{};

    response.mti = message.mti == "0100" ? "0110" : "0210";

    // Copy relevant transaction fields.
    for (const int de : {3, 4, 7, 11, 12, 13, 37, 41, 42, 49}) {
        if (message.present[de]) {
            response.present[de] = true;
            response.fields[de] = message.fields[de];
        }
    }

    // Set the local decline response code.
    response.present[39] = true;
    response.fields[39] = policy_result.response_code;

    // Compose the ISO 8583 response payload.
    const std::string response_payload = parser.compose(response);

    const std::size_t length = response_payload.size();

    if (length == 0 || length > 65535) {
        throw std::runtime_error("Invalid response length");
    }

    // Add the two-byte TCP header.
    local_response.push_back(
        static_cast<char>((length >> 8U) & 0xFFU)
    );

    local_response.push_back(
        static_cast<char>(length & 0xFFU)
    );

    local_response.append(response_payload);

    // Update the original transaction with the local outcome.
    record_transaction(response, "response");

    log("Local rejection: DE39=" + policy_result.response_code
        + " Reason=" + policy_result.reason);


    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            Clock::now() - started
        ).count();

    log("Local rejection latency: " +
        std::to_string(elapsed) +
        " ms, outcome=" + policy_result.response_code);

    return false;

}

// Queues data to be sent to the client.
void Session::enqueue_client_write(std::string data) {
    if (stopped_) {
        return;
    }

    const bool writing = !client_write_queue_.empty();

    client_write_queue_.push_back(std::move(data));

    if (!writing) {
        write_client_queue();
    }
}

// Sends queued messages sequentially to the client.
void Session::write_client_queue() {
    if (stopped_ || client_write_queue_.empty()) {
        return;
    }

    auto self = shared_from_this();

    asio::async_write(
        client_,
        asio::buffer(client_write_queue_.front()),
        [self](const boost::system::error_code& error, std::size_t) {
            if (self->stopped_) {
                return;
            }

            if (error) {
                self->stop();
                return;
            }

            self->client_write_queue_.pop_front();

            self->write_client_queue();

            if (self->authorizer_eof_ &&
                self->client_write_queue_.empty()) {
                self->half_close(self->client_);
                self->finish_if_done();
            }
        }
    );
}

// Processes buffered client frames and routes each message.
void Session::process_pending_requests() {
    if (stopped_) {
        return;
    }

    try {
        std::string frame;

        while (extract_client_frame(frame)) {
            std::string local_response;

            const bool forward =
                process_client_frame(frame, local_response);

            if (!forward) {
                enqueue_client_write(std::move(local_response));
                continue;
            }

            auto self = shared_from_this();

            auto outgoing =
                std::make_shared<std::string>(std::move(frame));

            asio::async_write(
                authorizer_,
                asio::buffer(*outgoing),
                [self, outgoing](
                    const boost::system::error_code& error,
                    std::size_t
                ) {
                    if (error) {
                        self->stop();
                        return;
                    }

                    self->process_pending_requests();
                }
            );

            return;
        }

        read_client();

    } catch (const ParseError&) {
        log("Invalid client ISO8583 message");
        stop();

    } catch (const std::exception&) {
        log("Client frame processing failed");
        stop();
    }
}


// Receives client bytes and buffers complete ISO8583 frames.
void Session::read_client() {
    auto self = shared_from_this();

    client_.async_read_some(
        asio::buffer(to_authorizer_),
        [self](
            const boost::system::error_code& error,
            std::size_t bytes
        ) {
            if (self->stopped_) {
                return;
            }

           if (error == asio::error::eof) {
                if (!self->pending_requests_.empty()) {
                    log("Truncated client frame");
                    self->stop();
                    return;
                }

                self->client_eof_ = true;
                self->half_close(self->authorizer_);
                self->finish_if_done();
            } else if (error) {
                self->stop();
            } else {
                self->pending_requests_.append(
                    self->to_authorizer_.data(),
                    bytes
                );

                self->process_pending_requests();
            }
        }
    );
}

// Receives upstream responses and queues them for the client.
// Receives complete upstream frames and queues them for the client.
void Session::read_authorizer() {
    auto self = shared_from_this();

    authorizer_.async_read_some(
        asio::buffer(to_client_),
        [self](const boost::system::error_code& error,
               std::size_t bytes) {

            if (self->stopped_) {
                return;
            }

            if (error == asio::error::eof) {
                if (!self->pending_responses_.empty()) {
                    log("Truncated upstream frame");
                    self->stop();
                    return;
                }

                self->authorizer_eof_ = true;

                if (self->client_write_queue_.empty()) {
                    self->half_close(self->client_);
                    self->finish_if_done();
                }

                return;
            }

            if (error) {
                self->stop();
                return;
            }

            self->pending_responses_.append(
                self->to_client_.data(), bytes
            );

            try {
                static const Iso8583Parser parser{};

                while (self->pending_responses_.size() >= 2) {
                    const auto b0 = static_cast<unsigned char>(
                        self->pending_responses_[0]
                    );

                    const auto b1 = static_cast<unsigned char>(
                        self->pending_responses_[1]
                    );

                    const std::size_t length =
                        (static_cast<std::size_t>(b0) << 8U) | b1;

                    if (length == 0) {
                        throw std::runtime_error(
                            "Invalid upstream frame length"
                        );
                    }

                    if (self->pending_responses_.size() < 2 + length) {
                        break;
                    }

                    std::string frame =
                        self->pending_responses_.substr(0, 2 + length);

                    self->pending_responses_.erase(0, 2 + length);

                    const auto message = parser.parse(frame.substr(2));

                    try {
                        self->record_transaction(message, "response");
                    } catch (const std::exception&) {
                        log("Upstream persistence failed");
                    }

                    self->enqueue_client_write(std::move(frame));
                    self->complete_upstream_request(message);
                }

                self->read_authorizer();

            } catch (const std::exception&) {
                log("Invalid upstream frame");
                self->stop();
            }
        }
    );
}


void Session::half_close(tcp::socket& socket) {
    boost::system::error_code ignored;
    socket.shutdown(tcp::socket::shutdown_send,ignored);
}
void Session::finish_if_done() {
    if (client_eof_ &&
        authorizer_eof_ &&
        client_write_queue_.empty()) {

        stop();
    }
}
void Session::stop() {
    if (stopped_) {
        return;
    }

    stopped_ = true;

    boost::system::error_code ignored;

    upstream_timer_.cancel(ignored);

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
