// Navigation is independent of quest mutation. Only a native registered target
// is evidence of a current goal. Never write a player's quest or target table
// to draw these hints. Resolve portable static refs on the HUD thread.
    struct DoorLink {
        RE::ObjectRefHandle door, other;
    };
    bool Usable(RE::TESObjectREFR* ref)
    {
        return ref && !ref->IsDeleted() && !ref->IsDisabled() && ref->GetParentCell();
    }
    bool IsDoor(RE::TESObjectREFR* ref)
    {
        return Usable(ref) && ref->GetBaseObject() &&
            ref->GetBaseObject()->GetFormType()==RE::FormType::Door;
    }
    std::vector<DoorLink> ReadDoorLinks(RE::TESObjectCELL* cell)
    {
        std::vector<DoorLink> result;
        if (!cell) return result;
        unsigned examined=0;
        cell->ForEachReference([&](RE::TESObjectREFR* ref) {
            if (++examined>1024 || result.size()>=24) return RE::BSContainer::ForEachResult::kStop;
            if (IsDoor(ref)) {
                const auto* extra=ref->extraList.GetByType<RE::ExtraTeleport>();
                if (extra && extra->teleportData) {
                    auto linked=extra->teleportData->linkedDoor.get();
                    if (IsDoor(linked.get()) && FormKey::From(ref) && FormKey::From(linked.get()))
                        result.push_back({ref->CreateRefHandle(),linked->CreateRefHandle()});
                }
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });
        return result;
    }
    RE::FormID GuideWorld(RE::TESObjectREFR* ref)
    {
        if (!Usable(ref) || ref->GetParentCell()->IsInteriorCell()) return 0;
        auto* world=ref->GetWorldspace();
        return world?world->GetFormID():0;
    }
    std::string GuideName(RE::TESQuest* q,RE::BGSQuestObjective* o,RE::TESObjectREFR* ref)
    {
        const std::string text=o?o->displayText.c_str():"";
        // Alias substitution lives in the native quest journal. For an absent
        // quest we cannot resolve that text reliably; use the actual target.
        if (!text.empty() && text.size()<=100 && text.find('<')==text.npos) return text;
        auto name=FormName(ref->GetBaseObject());
        if (!name.empty() && name.size()<=100) return name;
        name=FormName(q);
        return name.size()<=100?name:"Shared objective";
    }
    void RefreshGuides(RE::PlayerCharacter* player)
    {
        if (!player || !Settings::Get().partyQuestMapGuides ||
            !Settings::Get().partyQuestTargetLabels || !Settings::Get().questTargetLabels) {
            PublishGuides({}); return;
        }
        // A fresh cache per refresh. No forcing cells to load, no relocation,
        // no arbitrary world search. One direct linked door is a verified route.
        static Clock::time_point last{};
        const auto now=Clock::now();
        if (now-last<2s) return;
        last=now;
        std::vector<GuidePoint> out;
        std::map<RE::FormID,std::vector<DoorLink>> exits;
        std::set<std::tuple<RE::FormID,RE::FormID,unsigned,bool>> seen;
        auto* ourCell=player->GetParentCell();
        if (!ourCell) { PublishGuides({}); return; }
        const auto ourWorld=GuideWorld(player);
        auto doors=[&](RE::TESObjectCELL* cell)->const std::vector<DoorLink>& {
            static const std::vector<DoorLink> empty;
            if (!cell) return empty;
            const auto key=cell->GetFormID();
            if (auto it=exits.find(key);it!=exits.end()) return it->second;
            if (exits.size()>=24) return empty;
            return exits.emplace(key,ReadDoorLinks(cell)).first->second;
        };
        auto add=[&](RE::TESObjectREFR* anchor,RE::TESQuest* q,unsigned goal,
                     const std::string& name,bool party,bool door) {
            if (out.size()>=128 || !Usable(anchor) ||
                !seen.emplace(anchor->GetFormID(),q->GetFormID(),goal,party).second) return;
            auto pos=anchor->GetPosition();
            if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return;
            out.push_back({anchor->GetFormID(),GuideWorld(anchor),anchor->GetParentCell()->GetFormID(),pos,name,party,door});
        };
        auto route=[&](RE::TESQuest* q,RE::BGSQuestObjective* o,RE::TESObjectREFR* ref,bool party) {
            if (!Usable(ref) || ref==player) return;
            auto* cell=ref->GetParentCell();
            const auto name=GuideName(q,o,ref);
            // Ordinary peer target, even when the local quest is absent,
            // finished or using another radiant instance. Mark it as PARTY.
            if (party) add(ref,q,o->index,name,true,false);
            if (!cell->IsInteriorCell()) return;
            // Direct entrances from the current cell are useful even when
            // the destination interior itself has never loaded.
            if (cell!=ourCell) {
                for (const auto& link:doors(ourCell)) {
                    auto door=link.door.get(), other=link.other.get();
                    if (Usable(door.get()) && Usable(other.get()) && other->GetParentCell()==cell)
                        add(door.get(),q,o->index,name,party,true);
                }
            }
            // Resolve exterior/adjacent entrance from the destination cell's
            // actual teleport door. Do not select unrelated nearby buildings.
            for (const auto& link:doors(cell)) {
                auto from=link.door.get(), to=link.other.get();
                if (!Usable(from.get()) || !Usable(to.get())) continue;
                if ((cell!=ourCell && (to->GetParentCell()==ourCell ||
                    (ourWorld && GuideWorld(to.get())==ourWorld))) ||
                    (party && GuideWorld(to.get()))) {
                    add(to.get(),q,o->index,name,party,true);
                }
            }
        };
        auto each=[&](const Row& row,bool peer) {
            if (!(row.flags&kRunning) || !(row.flags&kTracked) || (row.flags&(kComplete|kFailed))) return;
            auto* q=row.key.Resolve<RE::TESQuest>();
            if (!Journal::Allowed(q)) return;
            const auto here=localRows.find(Lower(row.key.ToString()));
            for (const auto& [n,g]:row.goals) {
                if (g.state!=1 || g.registered=="-") continue;
                RE::BGSQuestObjective* objective=nullptr;
                for (auto* o:q->objectives) if (o && o->index==n) { objective=o;break; }
                if (!objective || !objective->targets || objective->numTargets>Journal::kMaxTargets) continue;
                for (auto token:Split(g.registered,',')) {
                    auto parts=Split(token,';');
                    unsigned slot{};
                    if (parts.size()!=3 || !BetaRules::Read(parts[0],slot)) continue;
                    bool defined=false;
                    for (std::uint32_t j=0;j<objective->numTargets;++j)
                        if (auto* t=objective->targets[j];t && t->alias==slot) defined=true;
                    if (!defined) continue;
                    // If the local player already has this exact native marker,
                    // it must not be duplicated as a second map icon.
                    if (peer && here!=localRows.end() && (here->second.flags&kRunning) &&
                        (here->second.flags&kTracked)) {
                        auto goal=here->second.goals.find(n);
                        if (goal!=here->second.goals.end() && goal->second.state==1 &&
                            ContainsToken(goal->second.registered,token)) continue;
                    }
                    auto key=FormKey::Parse(parts[1],parts[2]);
                    auto* ref=key?key->Resolve<RE::TESObjectREFR>():nullptr;
                    if (ref) route(q,objective,ref,peer);
                }
            }
        };
        // Peer-only guidance gets the budget first. Local markers are already
        // available natively, apart from the direct entrance hints.
        for (const auto& [id,r]:remote) if (now-r.received<=30s) each(r.row,true);
        for (const auto& [id,row]:localRows) each(row,false);
        const auto partyCount=std::count_if(out.begin(),out.end(),[](const auto& p){return p.party;});
        const auto doorCount=std::count_if(out.begin(),out.end(),[](const auto& p){return p.door;});
        Report("guides",std::format("navigation hints={} party={} entrances={}",out.size(),partyCount,doorCount));
        PublishGuides(std::move(out));
    }
