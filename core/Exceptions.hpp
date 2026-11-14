#pragma once

#include <stdexcept>

class ClassInstancesAmountLimitException : public std::runtime_error {
    public:
        using std::runtime_error::runtime_error;
};
