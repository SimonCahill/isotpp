// Windows SDK headers define OVERFLOW as a preprocessor macro. Keep the public
// API parseable when a consumer includes those headers before isotpp.
#define OVERFLOW 3
#include "isotpp/isotpp.hpp"

int main() {
    return isotpp::types::ReturnValue::OVERFLOW_OCCURRED ==
                   static_cast<isotpp::types::ReturnValue>(3)
               ? 0
               : 1;
}
