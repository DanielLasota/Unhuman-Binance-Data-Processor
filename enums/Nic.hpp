#pragma once

#include <array>
#include <cstdint>
#include <string>


struct Nic {
        std::string pci;
        std::string mac;
        std::string address;
        std::string gateway;
        int prefix{};
};
