#include "iso8583_parser.hpp"

#include <utility>

namespace payment_gateway {

// This function converts a single hexadecimal character to its integer value.
static int hex_to_int(char c){
    if(c >= '0' && c <= '9') {
        return c - '0';
    } else if(c >= 'A' && c <= 'F') {
        return 10 + (c - 'A');
    } else if(c >= 'a' && c <= 'f') {
        return 10 + (c - 'a');
    } else {
        throw ParseError("hex_to_int: invalid hex character");
    }
}

Iso8583Parser::Iso8583Parser(FieldTable fields)
    : fields_(std::move(fields)) {}

Iso8583Parser::FieldTable Iso8583Parser::nibss_fields() {
    FieldTable table{};

    // TODO 4: Describe the supported NIBSS Data Elements.
    // Example syntax (check the specification before entering a DE):
    // table[3] = {FieldFormat::fixed, 6};
    // For FIXED, 'maximum' is the exact field width.
    // For LLVAR/LLLVAR, 'maximum' is the largest allowed data length.

    table[2] = {FieldFormat::llvar, 19};
    table[3] = {FieldFormat::fixed, 6};
    table[4] = {FieldFormat::fixed, 12};
    table[7] = {FieldFormat::fixed, 10};
    table[11] = {FieldFormat::fixed, 6};
    table[12] = {FieldFormat::fixed, 6};
    table[13] = {FieldFormat::fixed, 4};
    table[14] = {FieldFormat::fixed, 4};
    table[18] = {FieldFormat::fixed, 4};
    table[22] = {FieldFormat::fixed, 3};
    table[25] = {FieldFormat::fixed, 2};
    table[32] = {FieldFormat::llvar, 11};
    table[35] = {FieldFormat::llvar, 37};
    table[37] = {FieldFormat::fixed, 12};
    table[39] = {FieldFormat::fixed, 2};
    table[41] = {FieldFormat::fixed, 8};
    table[42] = {FieldFormat::fixed, 15};
    table[49] = {FieldFormat::fixed, 3};
    table[55] = {FieldFormat::lllvar, 510};
    table[123] = {FieldFormat::lllvar, 15};

    return table;
}

std::string Iso8583Parser::parse_fixed(const std::string& wire, // Wire is the whole message
                                       std::size_t& offset, // Offset is the current position in the wire (the cursor)
                                       std::size_t length) { // Length is the number of bytes to read from the wire for that specific field
    // TODO 1: Check the remaining bytes, extract and advance the offset.
    // Secure coding hint: check 'offset > wire.size()' FIRST. Then compare
    // 'length > wire.size() - offset' to avoid addition overflow.
    if(offset > wire.size() || length > wire.size() - offset) {
        throw ParseError("parse_fixed: insufficient bytes");
    }

    
    std::string result = wire.substr(offset, length);
    offset += length;
    return result;  
}

std::string Iso8583Parser::parse_llvar(const std::string& wire,
                                       std::size_t& offset,
                                       std::size_t maximum) {
    // TODO 2: Read and validate a TWO-digit decimal length prefix.
    // Reject non-digits, oversized lengths and truncated values.
    

    std::string prefix = parse_fixed(wire, offset, 2);
    std::size_t length = 0; // Initialize length to 0 before parsing the prefix

    for (char c : prefix) {
        if (c < '0' || c > '9') {
            throw ParseError("parse_llvar: non-digit length prefix");
        }

        length = length * 10 + (c - '0'); // Convert character to integer and accumulate the length
        
        
    }

    if(length > maximum) { // Check if the length exceeds the maximum allowed length
        throw ParseError("parse_llvar: length exceeds maximum");
    }

    return parse_fixed(wire, offset, length);
}




std::string Iso8583Parser::parse_lllvar(const std::string& wire,
                                        std::size_t& offset,
                                        std::size_t maximum) {
    // TODO 2: Same operation, with a THREE-digit decimal length prefix.
    // Consider sharing a private helper with parse_llvar.
    
    
    std::string prefix = parse_fixed(wire, offset, 3);
    std::size_t length = 0; // Initialize length to 0 before parsing the prefix

    for (char c : prefix) {
        if (c < '0' || c > '9') {
            throw ParseError("parse_lllvar: non-digit length prefix");
        }

        length = length * 10 + (c - '0'); // Convert character to integer and accumulate the length
        
    }

    if(length > maximum) { // Check if the length exceeds the maximum allowed length
        throw ParseError("parse_lllvar: length exceeds maximum");
    }

    return parse_fixed(wire, offset, length);
}

Iso8583Parser::PresenceMap Iso8583Parser::parse_bitmaps(
    const std::string& wire, std::size_t& offset) {
    

    PresenceMap present{};
    bool has_secondary_bitmap = false;

    // Read the primary bitmap (16 hexadecimal characters)
    std::string primary_bitmap = parse_fixed(wire, offset, 16);

    for(std::size_t i = 0; i < primary_bitmap.size(); ++i) { // Loop through each character in the primary bitmap
        int value = hex_to_int(primary_bitmap[i]); // Convert the hexadecimal character to its integer value

        for(int bit = 0; bit < 4; bit++) { // Loop through each bit in the hexadecimal character
            bool is_present = (value & (8 >> bit)) != 0;
            
            std::size_t de = i * 4 + bit + 1; // Calculate the DE number based on the position in the bitmap


            if(de == 1) { // If DE1 is present, read the secondary bitmap
                has_secondary_bitmap = is_present;
            } else {
                present[de] = is_present; // Set the presence of the DE in the presence map
            }
        }

        
    }

    // If DE1 is present, read the secondary bitmap
    if(has_secondary_bitmap) { 
        std::string secondary_bitmap = parse_fixed(wire, offset, 16);

        for(std::size_t i = 0; i < secondary_bitmap.size(); ++i) { // Loop through each character in the secondary bitmap
            int value = hex_to_int(secondary_bitmap[i]); // Convert the hexadecimal character to its integer value

            for(int bit = 0; bit < 4; bit++) { // Loop through each bit in the hexadecimal character
                bool is_present = (value & (8 >> bit)) != 0;
                
                std::size_t de = i * 4 + bit + 65; // Calculate the DE number based on the position in the bitmap

                present[de] = is_present; // Set the presence of the DE in the presence map
            }
        }
    }

    return present;
}

ParsedMessage Iso8583Parser::parse(const std::string& payload) const {
    // TODO 5:
    // 1. Extract exactly four bytes of MTI.
    // 2. Decode bitmap(s).
    // 3. For each present DE, look up fields_[de].
    // 4. Dispatch to FIXED, LLVAR or LLLVAR.
    // 5. Reject unsupported DEs and extra bytes after the last field.
    // 6. Return only a complete ParsedMessage.

    ParsedMessage message{};
    std::size_t offset = 0; // Initialize the offset to 0 before parsing the payload

    message.mti = parse_fixed(payload, offset, 4); // Extract the MTI from the payload

    message.present = parse_bitmaps(payload, offset); // Decode the bitmap(s) and update the presence map

    for(std::size_t de = 2; de < message.present.size(); de++) { 
        if(!message.present[de]) { // If the DE is not present, skip to the next DE
            continue;
        }
        
        const FieldSpec& spec = fields_[de]; // Look up the field specification for the DE

        if(spec.format == FieldFormat::fixed) { 
            message.fields[de] = parse_fixed(payload, offset, spec.maximum); 
        } else if(spec.format == FieldFormat::llvar) { 
            message.fields[de] = parse_llvar(payload, offset, spec.maximum);
        } else if(spec.format == FieldFormat::lllvar) {
            message.fields[de] = parse_lllvar(payload, offset, spec.maximum); 
        } else {
            throw ParseError("parse: Unsupported field format for DE" + std::to_string(de)); // Reject unsupported DEs
        }

    }

    if(offset != payload.size()) { // If there are extra bytes after the last field, throw an error
        throw ParseError("parse: Unexpected trailing bytes");
    }

    return message;
}

} // namespace payment_gateway
