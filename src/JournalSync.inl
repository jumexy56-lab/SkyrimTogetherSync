// Included by QuestSync.cpp, after ObjectiveCall and AliasKey.
// This channel exchanges displayed journal goals, without starting quests,
// advancing stages, forcing aliases or distributing rewards.
namespace Journal
{
    constexpr auto kMaxTargets = 12u;
    constexpr auto kMaxRows = 512u;
    Clock::time_point nextScan{}, nextRequest{}, reportAfter{};
    std::uint64_t connection{};
    bool fullSnapshot = true, requestPeer = false, reportPending = true;
    std::map<std::string, std::string> sent;
    // One log line per changed mismatch, rather than a stream of duplicates.
    std::map<std::string, std::string> compared;
    std::map<RE::FormID, Clock::time_point> trackingRequested;

    bool Allowed(RE::TESQuest* q)
    {
        if (!q) return false;
        const auto& cfg = Settings::Get();
        if (q->GetType() == RE::QUEST_DATA::Type::kMiscellaneous && !cfg.includeMiscQuests) return false;
        auto key = FormKey::From(q);
        if (!key || cfg.questBlocklist.contains(Lower(key->ToString()))) return false;
        const auto* edid = q->GetFormEditorID();
        return !edid || !cfg.questBlocklist.contains(Lower(edid));
    }

    // The fingerprint uses only static placed targets, never a runtime FormID.
    // It is deliberately empty if any target is missing or ambiguous.
    std::string Targets(RE::TESQuest* q, RE::BGSQuestObjective* o)
    {
        if (!o->targets || o->numTargets == 0 || o->numTargets > kMaxTargets) return {};
        std::set<std::string> values;
        for (std::uint32_t i = 0; i < o->numTargets; ++i) {
            auto* target = o->targets[i];
            if (!target) return {};
            auto key = AliasKey(q, target->alias);
            if (key.empty() || key.find_first_of("\n\r;") != std::string::npos) return {};
            values.insert(std::format("{};{}", target->alias, key));
        }
        // FormKey contains a pipe; replace it with a separator outside our wire format.
        std::string out;
        for (auto v : values) {
            std::replace(v.begin(), v.end(), '|', ';');
            if (!out.empty()) out += ',';
            out += v;
        }
        return Lower(out);
    }

#include "MarkerRepair.inl"

    void Reset()
    {
        connection = 0;
        nextScan = nextRequest = {};
        reportAfter = Clock::now() + 3s;
        reportPending = fullSnapshot = true;
        requestPeer = false;
        sent.clear();
        compared.clear();
        trackingRequested.clear();
        Markers::Reset();
    }

    // Send and log only actual displayed objectives. Hidden controller quests
    // are not started or changed, even when they happen to own a visible goal.
    std::map<std::string, std::string> Collect(bool report)
    {
        std::map<std::string, std::string> rows;
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) return rows;
        if (report) SKSE::log::info("[JOURNAL] BEGIN local objective report (connected={})", Net::IsConnected());
        for (auto* q : data->GetFormArray<RE::TESQuest>()) {
            if (!q || !q->IsEnabled() || q->IsCompleted()) continue;
            auto key = FormKey::From(q);
            if (!key) continue;
            for (auto* o : q->objectives) {
                if (!o || static_cast<unsigned>(o->state.get()) != 1) continue;
                auto targets = Targets(q, o);
                auto rowkey = std::format("{}|{}", key->ToString(), o->index);
                if (report) {
                    const auto* edid = q->GetFormEditorID();
                    SKSE::log::info("[JOURNAL] {} {} stage={} instance={} objective={} tracked={} targets={} text={}",
                        key->ToString(), edid ? edid : "", q->GetCurrentStageID(), q->currentInstanceID,
                        o->index, q->IsActive(), targets.empty() ? "unresolved/dynamic/none" : targets,
                        o->displayText.c_str());
                }
                if (!Allowed(q) || rows.size() >= kMaxRows) continue;
                auto row = std::format("{}|{}|{}|{}|{}|{}", key->ToString(), q->GetCurrentStageID(),
                    q->currentInstanceID, o->index, q->IsActive() ? 1 : 0,
                    targets.empty() ? "-" : targets);
                if (row.size() <= 1100) rows.emplace(std::move(rowkey), std::move(row));
            }
        }
        if (report) SKSE::log::info("[JOURNAL] END, {} shareable displayed objectives", rows.size());
        return rows;
    }

    void Receive(std::string_view payload, const Net::Incoming& in)
    {
        const auto& cfg = Settings::Get();
        if (!cfg.syncQuests || !in.sender || in.sender == Net::Connection()) return;
        if (payload == "JHELLO") {
            fullSnapshot = true;
            return;
        }
        if (payload.size() > 1500) return;
        const auto f = SplitFields(payload);
        if (f.size() != 8 || f[0] != "JOURNAL") return;
        unsigned stage{}, instance{}, index{}, tracked{};
        auto key = FormKey::Parse(f[1], f[2]);
        if (!key || !BetaRules::Read(f[3],stage) || stage > 65535 ||
            !BetaRules::Read(f[4],instance) || !BetaRules::Read(f[5],index) || index > 65535 ||
            !BetaRules::Read(f[6],tracked) || tracked > 1) return;
        auto* q = key->Resolve<RE::TESQuest>();
        if (!Allowed(q)) return;
        RE::BGSQuestObjective* objective = nullptr;
        for (auto* o : q->objectives) {
            if (o && o->index == index) { objective = o; break; }
        }
        const unsigned localState = objective ? static_cast<unsigned>(objective->state.get()) : 255;
        const auto here = objective && q->IsEnabled() ? Targets(q, objective) : std::string{};
        const bool sameTargets = !here.empty() && f[7] != "-" && here == f[7];
        const bool sameStage = stage == q->GetCurrentStageID();
        const bool sameInstance = instance == q->currentInstanceID;
        const auto keyString = std::format("{}|{}|{}", in.sender, key->ToString(), index);
        const auto detail = std::format("enabled={} completed={} localStage={} peerStage={} localInstance={} peerInstance={} localState={} localTracked={} peerTracked={} localTargets={} peerTargets={}",
            q->IsEnabled(), q->IsCompleted(), q->GetCurrentStageID(), stage, q->currentInstanceID,
            instance, localState, q->IsActive(), tracked, here.empty() ? "-" : here, f[7]);
        if (cfg.diagnostics && (compared.find(keyString) == compared.end() || compared[keyString] != detail)) {
            if (compared.size() >= 2048) compared.clear();
            compared[keyString] = detail;
            if (!sameStage || !sameInstance || !sameTargets || localState != 1 || q->IsActive() != (tracked != 0))
                SKSE::log::info("[JOURNAL] peer={} quest={} objective={} {}", DisplayName(in.senderName), key->ToString(), index, detail);
        }
        // The two options only touch journal presentation, never quest scripts/stages.
        // Match the exact stage, instance and all placed targets before changing anything.
        const bool display = cfg.repairJournalObjectives && tracked && JournalRules::CanDisplay(q->IsEnabled(), q->IsCompleted(),
            Busy(q), sameStage, sameInstance, sameTargets, localState);
        if (display) {
            ObjectiveCall(q, "SetObjectiveDisplayed", static_cast<int>(index), true, false);
            SKSE::log::info("[JOURNAL] requested displayed objective {} index {}", key->ToString(), index);
        }
        if (cfg.shareJournalTracking && tracked && JournalRules::CanTrack(q->IsActive(), q->IsEnabled(),
            q->IsCompleted(), Busy(q), sameStage, sameInstance, sameTargets, display ? 1u : localState)) {
            const auto now = Clock::now();
            auto& last = trackingRequested[q->GetFormID()];
            if (last != Clock::time_point{} && now - last < 5s) return;
            last = now;
            ObjectiveCall(q, "SetActive", true);
            SKSE::log::info("[JOURNAL] requested tracking {}", key->ToString());
        }
    }

    void Tick()
    {
        if (!State::inGame) return;
        const auto now = Clock::now();
        if (now < nextScan) return;
        nextScan = now + 3s;
        const auto id = Net::Connection();
        if (id != connection) {
            connection = id;
            sent.clear();
            compared.clear();
            fullSnapshot = requestPeer = true;
            nextRequest = now + 5s;
        }
        const bool report = reportPending && now >= reportAfter;
        if (report && Markers::SafeMenu()) reportPending = false;
        Markers::Tick(report && Markers::SafeMenu());
        if (report || (id && Net::IsConnected() && Settings::Get().syncQuests)) {
            auto rows = Collect(report);
            if (id && Net::IsConnected() && Settings::Get().syncQuests && now >= nextRequest) {
                if (requestPeer && Net::Broadcast(kChannel, "JHELLO")) requestPeer = false;
                for (auto& [key, row] : rows) {
                    auto it = sent.find(key);
                    if (fullSnapshot || it == sent.end() || it->second != row) {
                        if (Net::Broadcast(kChannel, "JOURNAL|" + row)) sent[key] = row;
                        else sent.erase(key);
                    }
                }
                std::erase_if(sent, [&](const auto& pair) { return !rows.contains(pair.first); });
                fullSnapshot = false;
            }
        }
    }

    class Input final : public RE::BSTEventSink<RE::InputEvent*>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* events, RE::BSTEventSource<RE::InputEvent*>*) override
        {
            if (!State::inGame) return RE::BSEventNotifyControl::kContinue;
            for (auto* e = events ? *events : nullptr; e; e = e->next) {
                auto* b = e->AsButtonEvent();
                if (!b || b->GetDevice() != RE::INPUT_DEVICE::kKeyboard || !b->IsDown() ||
                    b->GetIDCode() != Settings::Get().journalKey) continue;
                auto* ui = RE::UI::GetSingleton();
                if (!ui || ui->GameIsPaused() || ui->IsMenuOpen("Console") || ui->IsMenuOpen("Journal Menu") ||
                    ui->IsMenuOpen("Dialogue Menu") || ui->IsMenuOpen("Loading Menu") || ui->IsMenuOpen("Main Menu")) continue;
                SKSE::GetTaskInterface()->AddTask([] {
                    if (!State::inGame) return;
                    Markers::Reset();
                    reportPending = true;
                    reportAfter = Clock::now();
                    nextScan = {};
                    fullSnapshot = requestPeer = true;
                    PartyJournal::RequestReport();
                    Notify("Quest journal report requested");
                });
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    };
    void Install()
    {
        static Input input;
        if (auto* manager = RE::BSInputDeviceManager::GetSingleton())
            manager->AddEventSink<RE::InputEvent*>(&input);
        SKSE::log::info("[JOURNAL] Quest journal comparison installed");
    }
}
