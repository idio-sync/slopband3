#pragma once

// A stand-in for the ReXGlue SDK's (tests/stubs/src/sdk_compat/cvar.h): what's logged
// goes to the test, which defines TestLog.
#include <format>
#include <string>

void TestLog(std::string line);

#define REXLOG_INFO(...) TestLog(std::format(__VA_ARGS__))
#define REXLOG_WARN(...) TestLog(std::format(__VA_ARGS__))
