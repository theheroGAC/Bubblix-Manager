#pragma once

#include <cstdint>
#include <string>
#include <vector>

class ParamSfoWriter {
public:
    enum DataFormat : uint16_t {
        FMT_UTF8_SPECIAL = 0x0004,
        FMT_UTF8 = 0x0204,
        FMT_INT32 = 0x0404
    };

    void clear();
    void setString(const std::string &key, const std::string &value, uint32_t max_len);
    void setInt(const std::string &key, uint32_t value);
    std::vector<uint8_t> serialize() const;
    bool writeToFile(const std::string &path) const;

    static std::vector<uint8_t> buildBubbleSfo(const std::string &title_id,
                                               const std::string &title,
                                               const std::string &stitle,
                                               const std::string &app_ver = "01.00");

    static bool readStringFromBuffer(const uint8_t *buf, size_t size, const std::string &key, std::string &out);

private:
    struct Entry {
        std::string key;
        uint16_t format = FMT_UTF8;
        uint32_t max_len = 0;
        std::vector<uint8_t> data;
    };

    std::vector<Entry> entries_;
    void upsertEntry(Entry &&e);
};
