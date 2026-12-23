#include "sfo_writer.hpp"
#include <algorithm>
#include <cstring>
#include <psp2/io/fcntl.h>

namespace {

constexpr uint32_t kSfoMagic = 0x46535000U;
constexpr uint32_t kSfoVersion = 0x00000101U;

struct SfoHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t key_table_start;
    uint32_t data_table_start;
    uint32_t tables_entries;
};

struct SfoIndexEntry {
    uint16_t key_offset;
    uint16_t data_fmt;
    uint32_t data_len;
    uint32_t data_max_len;
    uint32_t data_offset;
};

uint32_t align4(uint32_t v) {
    return (v + 3U) & ~3U;
}

uint32_t readLe32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint16_t readLe16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

void appendLe16(std::vector<uint8_t> &out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void appendLe32(std::vector<uint8_t> &out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

}

void ParamSfoWriter::clear() {
    entries_.clear();
}

void ParamSfoWriter::upsertEntry(Entry &&e) {
    for (auto &existing : entries_) {
        if (existing.key == e.key) {
            existing = std::move(e);
            return;
        }
    }
    entries_.push_back(std::move(e));
}

void ParamSfoWriter::setString(const std::string &key, const std::string &value, uint32_t max_len) {
    uint32_t aligned_max = align4(max_len < 4 ? 4 : max_len);
    size_t copy_len = value.size();
    if (copy_len >= aligned_max) {
        copy_len = aligned_max - 1;
        while (copy_len > 0 && (static_cast<unsigned char>(value[copy_len]) & 0xC0) == 0x80) {
            copy_len--;
        }
    }
    Entry e;
    e.key = key;
    e.format = FMT_UTF8;
    e.max_len = aligned_max;
    e.data.assign(aligned_max, 0);
    if (copy_len > 0) {
        std::memcpy(e.data.data(), value.data(), copy_len);
    }
    e.data[copy_len] = 0;
    uint32_t actual_len = static_cast<uint32_t>(copy_len + 1);
    e.data.resize(actual_len);
    upsertEntry(std::move(e));
}

void ParamSfoWriter::setInt(const std::string &key, uint32_t value) {
    Entry e;
    e.key = key;
    e.format = FMT_INT32;
    e.max_len = 4;
    appendLe32(e.data, value);
    upsertEntry(std::move(e));
}

std::vector<uint8_t> ParamSfoWriter::serialize() const {
    std::vector<Entry> sorted = entries_;
    std::sort(sorted.begin(), sorted.end(), [](const Entry &a, const Entry &b) {
        return a.key < b.key;
    });

    uint32_t count = static_cast<uint32_t>(sorted.size());
    uint32_t key_table_start = static_cast<uint32_t>(sizeof(SfoHeader) + count * sizeof(SfoIndexEntry));

    std::vector<uint8_t> key_table;
    std::vector<uint16_t> key_offsets;
    key_offsets.reserve(count);

    for (const auto &e : sorted) {
        key_offsets.push_back(static_cast<uint16_t>(key_table.size()));
        key_table.insert(key_table.end(), e.key.begin(), e.key.end());
        key_table.push_back(0);
    }
    while ((key_table.size() & 3U) != 0) {
        key_table.push_back(0);
    }

    uint32_t data_table_start = key_table_start + static_cast<uint32_t>(key_table.size());
    std::vector<uint8_t> data_table;
    std::vector<uint32_t> data_offsets;
    data_offsets.reserve(count);

    for (const auto &e : sorted) {
        uint32_t off = static_cast<uint32_t>(data_table.size());
        data_offsets.push_back(off);
        uint32_t slot = align4(e.max_len);
        data_table.resize(off + slot, 0);
        size_t n = std::min<size_t>(e.data.size(), slot);
        if (n > 0) {
            std::memcpy(data_table.data() + off, e.data.data(), n);
        }
    }

    std::vector<uint8_t> out;
    out.reserve(data_table_start + data_table.size());

    appendLe32(out, kSfoMagic);
    appendLe32(out, kSfoVersion);
    appendLe32(out, key_table_start);
    appendLe32(out, data_table_start);
    appendLe32(out, count);

    for (uint32_t i = 0; i < count; i++) {
        appendLe16(out, key_offsets[i]);
        appendLe16(out, sorted[i].format);
        appendLe32(out, static_cast<uint32_t>(sorted[i].data.size()));
        appendLe32(out, align4(sorted[i].max_len));
        appendLe32(out, data_offsets[i]);
    }

    out.insert(out.end(), key_table.begin(), key_table.end());
    out.insert(out.end(), data_table.begin(), data_table.end());
    return out;
}

bool ParamSfoWriter::writeToFile(const std::string &path) const {
    std::vector<uint8_t> bin = serialize();
    SceUID fd = sceIoOpen(path.c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) {
        return false;
    }
    SceSSize wr = sceIoWrite(fd, bin.data(), static_cast<SceSize>(bin.size()));
    sceIoClose(fd);
    return wr == static_cast<SceSSize>(bin.size());
}

std::vector<uint8_t> ParamSfoWriter::buildBubbleSfo(const std::string &title_id,
                                                  const std::string &title,
                                                  const std::string &stitle,
                                                  const std::string &app_ver) {
    ParamSfoWriter w;
    w.setString("APP_VER", app_ver, 8);
    w.setInt("ATTRIBUTE", 32768);
    w.setInt("ATTRIBUTE2", 0);
    w.setInt("ATTRIBUTE_MINOR", 16);
    w.setString("BOOT_FILE", "", 32);
    w.setString("CATEGORY", "gd", 4);
    w.setString("CONTENT_ID", "", 48);
    w.setInt("EBOOT_APP_MEMSIZE", 0);
    w.setInt("EBOOT_ATTRIBUTE", 0);
    w.setInt("EBOOT_PHY_MEMSIZE", 0);
    w.setInt("LAREA_TYPE", 0);
    w.setString("NP_COMMUNICATION_ID", "", 16);
    w.setInt("PARENTAL_LEVEL", 0);
    w.setString("PSP2_DISP_VER", "01.000", 8);
    w.setInt("PSP2_SYSTEM_VER", 0);
    w.setString("STITLE", stitle, 52);
    w.setString("TITLE", title, 128);
    w.setString("TITLE_ID", title_id, 12);
    w.setString("VERSION", app_ver, 8);
    return w.serialize();
}

bool ParamSfoWriter::readStringFromBuffer(const uint8_t *buf, size_t size, const std::string &key, std::string &out) {
    if (!buf || size < 20) {
        return false;
    }
    if (readLe32(buf) != kSfoMagic) {
        return false;
    }
    uint32_t key_table_start = readLe32(buf + 8);
    uint32_t data_table_start = readLe32(buf + 12);
    uint32_t entries = readLe32(buf + 16);
    if (entries > 512 || 20 + entries * 16 > size) {
        return false;
    }

    for (uint32_t i = 0; i < entries; i++) {
        const uint8_t *ent = buf + 20 + i * 16;
        uint16_t k_off = readLe16(ent);
        uint16_t fmt = readLe16(ent + 2);
        uint32_t d_len = readLe32(ent + 4);
        uint32_t d_off = readLe32(ent + 12);

        size_t k_abs = static_cast<size_t>(key_table_start) + k_off;
        if (k_abs >= size) {
            continue;
        }
        size_t k_max = size - k_abs;
        size_t k_len = 0;
        while (k_len < k_max && buf[k_abs + k_len] != 0) {
            k_len++;
        }
        std::string cur_key(reinterpret_cast<const char *>(buf + k_abs), k_len);
        if (cur_key != key) {
            continue;
        }
        if (fmt != FMT_UTF8 && fmt != FMT_UTF8_SPECIAL) {
            return false;
        }
        size_t d_abs = static_cast<size_t>(data_table_start) + d_off;
        if (d_abs >= size) {
            return false;
        }
        size_t avail = std::min<size_t>(d_len, size - d_abs);
        size_t str_len = 0;
        while (str_len < avail && buf[d_abs + str_len] != 0) {
            str_len++;
        }
        out.assign(reinterpret_cast<const char *>(buf + d_abs), str_len);
        return true;
    }
    return false;
}
