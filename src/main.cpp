#include <Geode/Geode.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/LevelPage.hpp>
#include <algorithm>
#include <cstdlib>

using namespace geode::prelude;

namespace {
    constexpr int MODES = 8;
    char const* NAMES[MODES] = {"Cubo", "Nave", "Bola", "UFO", "Wave", "Robot", "Araña", "Swing"};
    char const* ICONS[MODES] = {
        "gj_iconBtn_off_001.png", "gj_shipBtn_off_001.png", "gj_ballBtn_off_001.png",
        "gj_birdBtn_off_001.png", "gj_dartBtn_off_001.png", "gj_robotBtn_off_001.png",
        "gj_spiderBtn_off_001.png", "gj_swingBtn_off_001.png"
    };
    // Unidades por segundo: 0.5x, 1x, 2x, 3x, 4x
    constexpr float SPEEDS[5] = {251.16f, 311.58f, 387.42f, 468.f, 576.f};

    struct Portal { float x; bool isSpeed; int value; };
    struct Section { int mode; float start; float end; }; // segundos
    struct Analysis { std::vector<Section> sections; float total = 0.f; };

    int modeFromID(int id) {
        switch (id) {
            case 12: return 0;   case 13: return 1;   case 47: return 2;
            case 111: return 3;  case 660: return 4;  case 745: return 5;
            case 1331: return 6; case 1933: return 7; default: return -1;
        }
    }

    int speedFromID(int id) {
        switch (id) {
            case 200: return 0;  case 201: return 1;  case 202: return 2;
            case 203: return 3;  case 1334: return 4; default: return -1;
        }
    }

    std::vector<std::string> split(std::string const& s, char sep) {
        std::vector<std::string> out;
        size_t from = 0;
        while (from <= s.size()) {
            size_t to = s.find(sep, from);
            if (to == std::string::npos) to = s.size();
            out.push_back(s.substr(from, to - from));
            from = to + 1;
        }
        return out;
    }

    void mergeEqual(std::vector<Section>& v) {
        std::vector<Section> out;
        for (auto const& s : v) {
            if (!out.empty() && out.back().mode == s.mode) out.back().end = s.end;
            else out.push_back(s);
        }
        v = out;
    }

    Analysis analyze(GJGameLevel* level) {
        Analysis result;
        std::string data = level->m_levelString;
        if (data.empty()) return result;
        if (data.rfind("kS", 0) != 0 && data.rfind("kA", 0) != 0) {
            data = std::string(ZipUtils::decompressString(data, false, 0));
        }
        if (data.empty()) return result;

        auto objects = split(data, ';');
        int startMode = 0, startSpeed = 1;
        auto header = split(objects[0], ',');
        for (size_t i = 0; i + 1 < header.size(); i += 2) {
            int value = std::atoi(header[i + 1].c_str());
            if (header[i] == "kA2" && value >= 0 && value < MODES) startMode = value;
            if (header[i] == "kA4") {
                // En el header: 0 = 1x, 1 = 0.5x, 2 = 2x, 3 = 3x, 4 = 4x
                startSpeed = value == 0 ? 1 : value == 1 ? 0 : std::clamp(value, 0, 4);
            }
        }

        std::vector<Portal> portals;
        float maxX = 0.f;
        for (size_t i = 1; i < objects.size(); i++) {
            if (objects[i].empty()) continue;
            auto kv = split(objects[i], ',');
            int id = 0;
            float x = 0.f;
            bool noTouch = false;
            for (size_t j = 0; j + 1 < kv.size(); j += 2) {
                int key = std::atoi(kv[j].c_str());
                if (key == 1) id = std::atoi(kv[j + 1].c_str());
                else if (key == 2) x = std::strtof(kv[j + 1].c_str(), nullptr);
                else if (key == 121) noTouch = kv[j + 1] == "1";
            }
            maxX = std::max(maxX, x);
            if (noTouch) continue;
            if (int m = modeFromID(id); m >= 0) portals.push_back({x, false, m});
            else if (int s = speedFromID(id); s >= 0) portals.push_back({x, true, s});
        }
        std::stable_sort(portals.begin(), portals.end(),
            [](Portal const& a, Portal const& b) { return a.x < b.x; });

        float endX = maxX + 340.f;
        float x = 0.f, time = 0.f, sectionStart = 0.f;
        int speed = startSpeed, mode = startMode;
        std::vector<Section> sections;
        for (auto const& p : portals) {
            float px = std::clamp(p.x, x, endX);
            time += (px - x) / SPEEDS[speed];
            x = px;
            if (p.isSpeed) speed = p.value;
            else if (p.value != mode) {
                sections.push_back({mode, sectionStart, time});
                sectionStart = time;
                mode = p.value;
            }
        }
        time += (endX - x) / SPEEDS[speed];
        sections.push_back({mode, sectionStart, time});

        // Niveles 2.2: el juego guarda la duración real en ticks (240 por segundo)
        if (level->m_timestamp > 0) {
            float real = level->m_timestamp / 240.f;
            float factor = real / time;
            for (auto& s : sections) { s.start *= factor; s.end *= factor; }
            time = real;
        }

        // Mínimo 1 segundo para contar
        std::erase_if(sections, [](Section const& s) { return s.end - s.start < 1.f; });
        mergeEqual(sections);

        result.sections = sections;
        result.total = time;
        return result;
    }

    class ModeButtons : public CCNode {
        Analysis m_data;

    public:
        static ModeButtons* create(Analysis data) {
            auto ret = new ModeButtons();
            if (ret->init()) {
                ret->m_data = std::move(data);
                ret->autorelease();
                return ret;
            }
            delete ret;
            return nullptr;
        }

        void onMode(CCObject* sender) {
            int mode = static_cast<CCNode*>(sender)->getTag();
            std::string text;
            int count = 0;
            float sum = 0.f, percent = 0.f;
            for (auto const& s : m_data.sections) {
                if (s.mode != mode) continue;
                float from = s.start / m_data.total * 100.f;
                float to = s.end / m_data.total * 100.f;
                sum += s.end - s.start;
                percent += to - from;
                text += fmt::format("<cy>{}.</c> {:.0f}% - {:.0f}%  <cg>({:.1f} s)</c>\n",
                    ++count, from, to, s.end - s.start);
            }
            if (count > 1) {
                text += fmt::format("\n<cl>Total:</c> {:.0f}%  <cg>({:.1f} s)</c>", percent, sum);
            }
            FLAlertLayer::create(nullptr, NAMES[mode], text, "OK", nullptr,
                300.f, count > 5, 220.f, 1.f)->show();
        }
    };

    void addModeButtons(GJGameLevel* level) {
        if (!level || level->isPlatformer()) return;
        auto scene = CCDirector::get()->getRunningScene();
        if (!scene || !scene->getChildren()) return;

        // La ventana "Level Stats" es la última alerta de la escena
        FLAlertLayer* alert = nullptr;
        for (unsigned int i = 0; i < scene->getChildrenCount(); i++) {
            auto child = static_cast<CCNode*>(scene->getChildren()->objectAtIndex(i));
            if (auto found = typeinfo_cast<FLAlertLayer*>(child)) alert = found;
        }
        if (!alert || !alert->m_mainLayer || !alert->m_buttonMenu) return;

        // Los niveles oficiales pueden venir sin el contenido cargado
        GJGameLevel* source = level;
        if (std::string(level->m_levelString).empty() && level->m_levelType == GJLevelType::Main) {
            source = GameLevelManager::get()->getMainLevel(level->m_levelID.value(), false);
        }
        if (!source) return;

        auto data = analyze(source);
        std::vector<int> present;
        for (int m = 0; m < MODES; m++) {
            if (std::any_of(data.sections.begin(), data.sections.end(),
                    [m](Section const& s) { return s.mode == m; })) {
                present.push_back(m);
            }
        }
        if (present.empty()) return;

        auto handler = ModeButtons::create(std::move(data));
        alert->m_mainLayer->addChild(handler);

        auto win = CCDirector::get()->getWinSize();
        int total = present.size();
        int left = (total + 1) / 2;
        for (int i = 0; i < total; i++) {
            bool isLeft = i < left;
            int row = isLeft ? i : i - left;
            int rows = isLeft ? left : total - left;

            auto sprite = CCSprite::createWithSpriteFrameName(ICONS[present[i]]);
            if (!sprite) continue;
            sprite->setScale(31.f / sprite->getContentSize().width);

            auto button = CCMenuItemSpriteExtra::create(
                sprite, handler, menu_selector(ModeButtons::onMode));
            button->setTag(present[i]);

            CCPoint pos = {
                win.width / 2.f + (isLeft ? -115.f : 115.f),
                win.height / 2.f + ((rows - 1) / 2.f - row) * 35.f
            };
            button->setPosition(pos - alert->m_buttonMenu->getPosition());
            alert->m_buttonMenu->addChild(button);
        }
    }
}

// Niveles online, guardados, diarios, eventos...
class $modify(LevelInfoLayer) {
    void onLevelInfo(CCObject* sender) {
        LevelInfoLayer::onLevelInfo(sender);
        addModeButtons(m_level);
    }
};

// Niveles oficiales
class $modify(LevelPage) {
    void onInfo(CCObject* sender) {
        LevelPage::onInfo(sender);
        addModeButtons(m_level);
    }
};

