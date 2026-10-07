// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "media_tools.hpp"

#include <algorithm>

#include "media_player.hpp"
#include "player_screen.hpp"

namespace stackchan::app::media_tools {

using tools::result;
using tools::str_arg;
using tools::tool;

conversation::ToolDefinition control_definition()
{
    return tool("media_control", "Control what's playing.",
                R"({"type":"object","properties":{"action":{"type":"string","enum":)"
                R"(["pause","resume","stop","next","previous","skip_forward","skip_back","volume_up","volume_down","favorite","unfavorite"]},)"
                R"("seconds":{"type":"integer","description":"for skip_forward / skip_back, default 30"}},)"
                R"("required":["action"]})");
}

std::string control(const cJSON* args, std::function<void()>& after_reply)
{
    const std::string action = tools::lower(str_arg(args, "action"));
    const media::Status st = media::status();
    if (st.state == media::State::Idle) return result(false, "nothing is playing");
    if (action == "stop") {
        media::stop();
        return result(true, "stopped");
    }
    if (action == "pause") {
        if (st.state != media::State::Paused) media::toggle_pause();
        return result(true, "paused");
    }
    // Everything else ends up playing again, which needs the speaker.
    if (action == "resume" || action == "play") {
        after_reply = [] {
            if (media::status().state == media::State::Paused) media::toggle_pause();
            media_ui::open_player();
        };
    } else if (action == "next") {
        after_reply = [] {
            media::next();
            media_ui::open_player();
        };
    } else if (action == "previous") {
        after_reply = [] {
            media::previous();
            media_ui::open_player();
        };
    } else if (action == "skip_forward" || action == "skip_back") {
        const int secs = std::clamp(tools::int_arg(args, "seconds").value_or(30), 5, 3600);
        const std::int32_t delta = (action == "skip_back" ? -secs : secs) * 1000;
        after_reply = [delta] {
            media::seek_relative(delta);
            media_ui::open_player();
        };
    } else if (action == "favorite" || action == "unfavorite") {
        if (!media::can_favorite()) return result(false, "this one isn't from a library that keeps favourites");
        media::set_favorite(action == "favorite");
        return result(true, (action == "favorite" ? "added to favourites: " : "removed from favourites: ") + st.title);
    } else if (action == "volume_up" || action == "volume_down") {
        media::set_volume(media::volume() + (action == "volume_up" ? 40 : -40));
        return result(true, "volume " + std::to_string(media::volume() * 100 / 255) + "%");
    } else {
        return result(false, "unknown action");
    }
    return result(true, "ok");
}

} // namespace stackchan::app::media_tools
