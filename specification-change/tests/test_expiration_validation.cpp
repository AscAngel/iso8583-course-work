#include "expiration_validation.hpp"
#include <iostream>
#include <string>

using namespace payment_gateway;

int passed = 0;
int failed = 0;

void test(const std::string& name, const std::string& mti, int year,
          const std::string& de13, const std::string& de14, const std::string& expected) {
    ParsedMessage request{};
    request.mti = mti;

    if (!de13.empty()) {
        request.present[13] = true;
        request.fields[13] = de13;
    }

    if (!de14.empty()) {
        request.present[14] = true;
        request.fields[14] = de14;
    }

    std::string actual = validate_expiration(request, year);

    if (actual == expected) {
        std::cout << "PASS: " << name << '\n';
        ++passed;
    } else {
        std::cout << "FAIL: " << name << " Expected: " << expected << " Actual: " << actual << '\n';
        ++failed;
    }
}

int main() {
    // Valid and expired cards
    test("Valid card", "0100", 2026, "1209", "2701", "");
    test("Expired card", "0100", 2026, "1209", "2611", "54");

    // Expiration month boundaries
    test("First day of expiration month", "0100", 2026, "1201", "2612", "");
    test("Last day of expiration month", "0100", 2026, "1231", "2612", "");
    test("First day after expiration month", "0100", 2026, "1201", "2611", "54");
    test("Expired previous year", "0100", 2027, "0101", "2612", "54");

    // Invalid transaction dates
    test("Invalid transaction month", "0100", 2026, "1301", "2712", "30");
    test("Invalid transaction day", "0100", 2026, "0230", "2712", "30");
    test("April 31", "0100", 2026, "0431", "2712", "30");
    test("Non-numeric transaction date", "0100", 2026, "12AB", "2712", "30");
    test("Invalid transaction date length", "0100", 2026, "123", "2712", "30");

    // Leap years
    test("Valid leap year date", "0100", 2028, "0229", "2812", "");
    test("Invalid leap year date", "0100", 2026, "0229", "2712", "30");

    // Invalid expiration dates
    test("Invalid expiration month", "0100", 2026, "1209", "2613", "30");
    test("Expiration month zero", "0100", 2026, "1209", "2600", "30");
    test("Non-numeric expiration date", "0100", 2026, "1209", "26AB", "30");
    test("Invalid expiration date length", "0100", 2026, "1209", "261", "30");

    // Missing fields
    test("Missing DE13", "0100", 2026, "", "2712", "30");
    test("Missing DE14", "0100", 2026, "1209", "", "");
    test("Missing both dates", "0100", 2026, "", "", "");

    // Multiple applicable transaction types
    test("Expired financial request", "0200", 2026, "1209", "2611", "54");
    test("Expired administrative request", "0600", 2026, "1209", "2611", "54");
    test("Valid financial request", "0200", 2026, "1209", "2712", "");

    // Exempt messages
    test("Reversal request", "0400", 2026, "1209", "2611", "");
    test("Financial advice", "0220", 2026, "1209", "2611", "");
    test("Reversal advice", "0420", 2026, "1209", "2611", "");
    test("Authorization response", "0110", 2026, "1209", "2611", "");

    std::cout << "\nPassed: " << passed << '\n';
    std::cout << "Failed: " << failed << '\n';
    std::cout << "Total: " << passed + failed << '\n';

    return failed == 0 ? 0 : 1;
}