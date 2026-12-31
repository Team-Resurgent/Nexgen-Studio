// S3M and IT, which the engine doesn't play, made into an XM's bytes that it does.
#pragma once

#include <string>

namespace studio
{
    bool isS3m(const std::string& bytes);
    bool isIt(const std::string& bytes);
    // False, with why, if it can't be read. note says what was left out, if anything.
    bool s3mToXm(const std::string& bytes, std::string& xm, std::string& why);
    bool itToXm(const std::string& bytes, std::string& xm, std::string& why, std::string& note);
}
