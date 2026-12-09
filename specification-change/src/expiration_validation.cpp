#include "expiration_validation.hpp"

namespace payment_gateway {

namespace {

bool is_applicable(const ParsedMessage& request) {
    if (request.mti.size() != 4){
        return false;
    }
    if (!request.present[14]){
        return false;
    }
    if (request.mti[1] == '4'){
        return false;
    }

    return request.mti[2] == '0';
}

bool is_four_digits(const std::string& value) {
    return value.size() == 4 && value.find_first_not_of("0123456789") == std::string::npos;
}

bool is_leap_year(int year) {
    return year % 400 == 0 || (year % 4 == 0 && year % 100 != 0);
}

bool is_valid_transaction_date(const std::string& date, int year){
    if (!is_four_digits(date)){
        return false;
    }
    
    int month = std::stoi(date.substr(0, 2));
    int day = std::stoi(date.substr(2, 2));

    if (month < 1 || month > 12 || day < 1){
        return false;
    }

    int days_per_month[] = {
        31, 28, 31, 30, 31, 30,
        31, 31, 30, 31, 30, 31
    };

    if (is_leap_year(year)){
        days_per_month[1] = 29;
    }
    

    return day <= days_per_month[month - 1];
}

bool is_valid_expiration_date(const std::string& date) {
    if (!is_four_digits(date)){
        return false;
    }

    int month = std::stoi(date.substr(2, 2));

    return month >= 1 && month <= 12;
}

} 

std::string validate_expiration(const ParsedMessage& request, int transaction_year) {
    if (!is_applicable(request)){
        return "";
    }

    if (!request.present[13]){
        return "30";
    }
        
    const auto& transaction_date = request.fields[13];
    const auto& expiration_date = request.fields[14];

    if (!is_valid_transaction_date(transaction_date, transaction_year) || !is_valid_expiration_date(expiration_date)){
        return "30";
    }
        
    int transaction_month = std::stoi(transaction_date.substr(0, 2));

    int expiration_year = 2000 + std::stoi(expiration_date.substr(0, 2));
    int expiration_month = std::stoi(expiration_date.substr(2, 2));

    int transaction_period = transaction_year * 100 + transaction_month;
    int expiration_period = expiration_year * 100 + expiration_month;

    if (transaction_period > expiration_period){
        return "54";
    }

    return "";
}

} 