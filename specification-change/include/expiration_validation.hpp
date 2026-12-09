#pragma once

#include "iso8583_parser.hpp"
#include <string>

namespace payment_gateway {

std::string validate_expiration(
    const ParsedMessage& request,
    int transaction_year
);

}

