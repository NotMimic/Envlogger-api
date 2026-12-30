// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "exec/system/net.h"

#include <string>
#include <string_view>
#include <vector>

namespace rbx::exec::system::net {

inline std::vector<std::string>& postHosts() {
    static std::vector<std::string>& hosts = *new std::vector<std::string>;
    return hosts;
}

bool mayLeave(const Config& config, const std::string& method, const Url& url);

inline bool takesMessages(std::string_view host) {
    for (std::string_view site : {"discord.com", "discordapp.com", "discord.gg", "lewisakura.moe", "hyra.io", "guilded.gg", "slack.com", "telegram.org",
             "webhook.site", "pipedream.net", "zapier.com", "ifttt.com", "make.com", "requestbin.com"})
        if (host == site || (host.size() > site.size() && host.ends_with(site) && host[host.size() - site.size() - 1] == '.'))
            return true;
    return false;
}

}
