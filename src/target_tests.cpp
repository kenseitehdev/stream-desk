#include "target.hpp"
#include "companion_geometry.hpp"
#include "tools.hpp"
#include <cstdio>
int main() {
    const struct { const char *input; const char *expected; } cases[] = {
        {" @Monstercat ", "https://www.twitch.tv/monstercat"},
        {"twitch.tv/Twitch_Rivals/", "https://www.twitch.tv/twitch_rivals"},
        {"https://m.twitch.tv/Monstercat?foo=a", "https://www.twitch.tv/monstercat"},
        {"https://www.twitch.tv/videos/123456?t=5m", "https://www.twitch.tv/videos/123456"},
        {"https://www.twitch.tv.evil.test/monstercat", nullptr},
        {"https://abc@twitch.tv/monstercat", nullptr},
        {"https://twitch.tv:444/monstercat", nullptr},
        {"http://www.twitch.tv/monstercat", nullptr},
        {"https://twitch.tv/videos/a", nullptr},
        {"https://twitch.tv/foo%2Fbar", nullptr},
        {"file:///etc/passwd", nullptr},
        {"", nullptr},
    };
    for (auto c : cases) {
        const auto parsed = parseTarget(QString::fromUtf8(c.input));
        if (bool(parsed) != bool(c.expected) ||
            (parsed && parsed->url().toString() != QString::fromUtf8(c.expected))) {
            std::fprintf(stderr, "Unexpected result for %s\n", c.input);
            return 1;
        }
    }
    const auto paired = companionGeometry(QRect(-1600, 25, 1600, 825));
    if (!paired.twitch.isValid() || paired.twitch.intersects(paired.opgg) ||
        paired.twitch.right() != -1 || paired.opgg.y() != 25) return 2;

}
