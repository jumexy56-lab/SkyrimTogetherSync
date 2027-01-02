// Local presentation only. The native quest-target registry drives Skyrim's
// map/compass and quest target tracking. Never copy a peer's raw reference,
// start a quest, set a stage, or manufacture a missing alias.
namespace Markers
{
    using Attempt = std::tuple<RE::FormID, std::uint32_t, std::uint16_t, std::uint16_t, std::uint32_t, RE::FormID>;
    std::set<Attempt> attempted;
    std::vector<RE::ObjectRefHandle> labels;
    std::map<RE::FormID, Clock::time_point> miscRequested;
    RE::FormID repathCell{};

    void Reset()
    {
        attempted.clear();
        labels.clear();
        miscRequested.clear();
        repathCell=0;
    }

    bool SafeMenu()
    {
        auto* ui = RE::UI::GetSingleton();
        return ui && !ui->GameIsPaused() && !ui->IsMenuOpen("Loading Menu") &&
            !ui->IsMenuOpen("Main Menu") && !ui->IsMenuOpen("Dialogue Menu") &&
            !ui->IsMenuOpen("Journal Menu") && !ui->IsMenuOpen("MapMenu") &&
            !ui->IsMenuOpen("Console") && !ui->IsMenuOpen("InventoryMenu") &&
            !ui->IsMenuOpen("ContainerMenu") && !ui->IsMenuOpen("BarterMenu") &&
            !ui->IsMenuOpen("Crafting Menu") && !ui->IsMenuOpen("Sleep/Wait Menu") &&
            !ui->IsMenuOpen("MagicMenu") && !ui->IsMenuOpen("Fader Menu");
    }

    bool Registered(RE::PlayerCharacter* player, RE::TESQuest* quest, RE::TESQuestTarget* target)
    {
        RE::BSSpinLockGuard guard(player->GetQuestTargetsLock());
        auto& table = player->GetQuestTargets();
        auto it = table.find(quest);
        if (it == table.end() || !it->second) return false;
        auto& targets = *it->second;
        return std::find(targets.begin(), targets.end(), target) != targets.end();
    }

    void Tick(bool report)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->GetParentCell() || !SafeMenu() || REL::Module::IsVR()) return;
        const auto& cfg = Settings::Get();
        labels.clear();
        if (!report && !Net::IsConnected()) return;
        auto& journal = player->GetPlayerRuntimeData().objectives;
        if (journal.size() > 8192) {
            if (report) SKSE::log::warn("[MARKERS] Unexpected journal size {}; skipped", journal.size());
            return;
        }
        if (report) SKSE::log::info("[MARKERS] BEGIN player journal ({} entries), repair={} trackMisc={}", journal.size(), cfg.restoreQuestMarkers, cfg.trackMiscObjectives);
        unsigned repairs = 0, activations = 0, missing = 0;
        bool haveRegistered=false;
        for (const auto& inst : journal) {
            auto* objective = inst.Objective;
            if (!objective || inst.InstanceState != RE::QUEST_OBJECTIVE_STATE::kDisplayed) continue;
            auto* q = objective->ownerQuest;
            if (!q || !q->IsEnabled() || !q->IsRunning() || q->IsCompleted() ||
                inst.instanceID != q->currentInstanceID ||
                objective->state.get() != RE::QUEST_OBJECTIVE_STATE::kDisplayed ||
                !objective->targets || !objective->numTargets || objective->numTargets > kMaxTargets ||
                !Allowed(q)) continue;
            const bool busy = Busy(q);
            const bool active = q->IsActive();
            for (std::uint32_t i = 0; i < objective->numTargets; ++i) {
                auto* target = objective->targets[i];
                if (!target) continue;
                auto ref = q->GetAliasedRef(target->alias).get();
                const bool valid = ref && ref.get() != player && !ref->IsDeleted() && !ref->IsDisabled();
                const bool conditional = static_cast<bool>(target->conditions);
                const bool registered = Registered(player, q, target);
                if (report) {
                    const auto* edid = q->GetFormEditorID();
                    SKSE::log::info("[MARKERS] quest={:08X} {} stage={} instance={} objective={} alias={} ref={:08X} tracked={} registered={} valid={} conditional={} busy={}",
                        q->GetFormID(), edid ? edid : "", q->GetCurrentStageID(), inst.instanceID,
                        objective->index, target->alias, ref ? ref->GetFormID() : 0u,
                        active, registered, valid, conditional, busy);
                }
                if (!registered) ++missing;
                if (registered && valid && active) haveRegistered=true;
                // Don't guess the meaning of condition expressions or force
                // targets which belong to a hidden branch of a quest.
                if (!valid || busy || conditional) continue;
                if (!active && cfg.trackMiscObjectives && activations < 8 &&
                    q->GetType() == RE::QUEST_DATA::Type::kMiscellaneous) {
                    const auto now = Clock::now();
                    auto& last = miscRequested[q->GetFormID()];
                    if (last == Clock::time_point{}) {
                        last = now;
                        ObjectiveCall(q, "SetActive", true);
                        ++activations;
                        SKSE::log::info("[MARKERS] requested tracking displayed miscellaneous quest {:08X}", q->GetFormID());
                    }
                }
                if (!cfg.restoreQuestMarkers || !active || registered || repairs >= 2 || !Net::IsConnected()) continue;
                // Never write to the native target registry. A force redisplay
                // requests the engine's own condition/target evaluation.
                Attempt attempt{q->GetFormID(), inst.instanceID, q->GetCurrentStageID(),
                    objective->index, i, ref->GetFormID()};
                if (attempted.size() >= 4096 || !attempted.insert(attempt).second) continue;
                ObjectiveCall(q, "SetObjectiveDisplayed", static_cast<int>(objective->index), true, true);
                ObjectiveCall(q, "SetActive", true);
                ++repairs;
            }
        }
        // Engine-owned native compass route refresh, not a registry insertion.
        const auto cell=player->GetParentCell()->GetFormID();
        if (haveRegistered && Net::IsConnected() && cfg.shareJournalTracking &&
            (report || cell!=repathCell)) {
            player->GetPlayerFlags().forceQuestTargetRepath=true;
            repathCell=cell;
        }
        if (report || repairs || activations) SKSE::log::info("[MARKERS] END missing={} restored={} trackingRequests={}", missing, repairs, activations);
    }
}
