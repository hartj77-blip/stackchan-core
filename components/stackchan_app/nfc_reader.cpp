// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

// Only M5 headers here (see nfc_reader.hpp for why).
#include "nfc_reader.hpp"

#include <algorithm>
#include <cctype>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <M5Unified.h>
#include <M5UnitUnified.h>
#include <M5UnitUnifiedNFC.h>

namespace stackchan::app::nfc::reader {

namespace {

m5::unit::UnitUnified g_units;
m5::unit::UnitNFC g_unit{};
m5::nfc::NFCLayerA g_nfc{g_unit};
m5::nfc::a::PICC g_picc{}; // the card detect() activated

} // namespace

bool begin()
{
    // M5Unified's I2C_Class locks the bus it shares with the PY32, touch and
    // battery monitor.
    return g_units.add(g_unit, m5::In_I2C) && g_units.begin();
}

bool detect(Card& out)
{
    g_units.update();
    g_picc = {};
    if (!g_nfc.detect(g_picc, 60)) return false;
    out = {};
    out.uid = g_picc.uidAsString();
    std::transform(out.uid.begin(), out.uid.end(), out.uid.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    out.identified = g_nfc.identify(g_picc) && g_nfc.reactivate(g_picc);
    out.type = out.identified ? g_picc.typeAsString() : "?";
    out.ndef = out.identified && g_picc.supportsNDEF();
    return true;
}

std::string read_text(const char* prefix)
{
    bool valid = false;
    if (!g_nfc.ndefIsValidFormat(valid) || !valid) return {};
    m5::nfc::ndef::TLV msg{};
    if (!g_nfc.ndefRead(msg) || !msg.isMessageTLV()) return {};
    for (auto&& r : msg.records()) {
        if (r.tnf() != m5::nfc::ndef::TNF::Wellknown) continue;
        const std::string p = r.payloadAsString();
        const auto at = p.find(prefix);
        if (at != std::string::npos) return p.substr(at + std::char_traits<char>::length(prefix));
    }
    return {};
}

bool write_text(const std::string& text, std::string& why)
{
    if (!g_picc.supportsNDEF()) {
        why = "This card can't store data - use Link instead";
        return false;
    }
    // The card is detected at the edge of range while it's still moving in;
    // a multi-page write there drops out halfway and leaves half an action on
    // the card. Let it settle, then write, retry, and check by reading back.
    vTaskDelay(pdMS_TO_TICKS(400));
    why = "Write failed - hold the card still";
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (attempt > 0) vTaskDelay(pdMS_TO_TICKS(250));
        g_nfc.deactivate();
        if (!g_nfc.reactivate(g_picc)) {
            why = "The card moved away - hold it still on the robot";
            continue;
        }
        bool valid = false;
        if (!g_nfc.ndefIsValidFormat(valid)) continue;
        // A blank Ultralight-family tag (NTAG) needs its NDEF capability container.
        if (!valid && g_picc.isMifareUltralight() && !g_nfc.mifareUltralightChangeFormatToNDEF()) {
            why = "Couldn't format the card";
            continue;
        }
        m5::nfc::ndef::TLV msg{m5::nfc::ndef::Tag::Message};
        m5::nfc::ndef::Record rec{};
        if (!rec.setTextPayload(text.c_str(), "en")) {
            why = "Action too big";
            return false;
        }
        msg.push_back(rec);
        if (msg.required() + 1 > g_picc.userAreaSize()) {
            why = "Card too small for this - use Link";
            return false;
        }
        if (!g_nfc.ndefWrite(msg)) continue;
        // Read back what's on the card now.
        m5::nfc::ndef::TLV back{};
        if (g_nfc.ndefRead(back) && back.isMessageTLV()) {
            for (auto&& r : back.records()) {
                if (r.payloadAsString().find(text) != std::string::npos) return true;
            }
        }
        why = "Written, but it didn't read back right - try again";
    }
    return false;
}

void release()
{
    g_nfc.deactivate();
}

} // namespace stackchan::app::nfc::reader
