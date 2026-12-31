#pragma once
#include <map>
#include <string>

namespace flightmap::takeoff {
using Fields = std::map<std::string,std::string>;
// All responses are UTF-8 JSON. The client only supplies form values.
std::string request(const std::string& webRoot, const std::string& action, const Fields& fields);
}
