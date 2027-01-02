// Included by QuestSync.cpp after JournalSync.inl. A separate, opt-in
// reconciliation layer; the existing native-first setting is not weakened.
namespace PartyJournal
{
    using PartyJournalRules::Stages;
    using PartyJournalRules::Action;
    constexpr auto kMaxJournal = 8192u;
    constexpr auto kMaxStages = 512u;
    constexpr auto kMaxRow = 5000u;
    constexpr unsigned kRunning=1, kComplete=2, kFailed=4, kTracked=8, kDisplayed=16, kHistoryValid=32;

    struct History {
        Stages defined, reached;
    };

    // The pinned STR client TESQuest.h documents that CommonLib's two
    // "executedStages" / "waitingStages" fields are the inline head of the
    // actual sorted stage definition list (0xE8, 0xF0). Read only. The first
    // three bytes of a stage are index and flags (bit 0 = reached).
    struct StageNode { const void* stage; const StageNode* next; };
    static_assert(sizeof(StageNode)==16);
    bool ReadBytes(const void* address, void* out, std::size_t n)
    {
        SIZE_T read{};
        return address && ReadProcessMemory(GetCurrentProcess(),address,out,n,&read) && read==n;
    }
    std::optional<History> ReadHistory(RE::TESQuest* q)
    {
        if (!q || REL::Module::IsVR()) return std::nullopt;
        // Match the native two pointer wide list head without dereferencing
        // CommonLib's misleading list-pointer type.
        History out;
        const void* address=std::addressof(q->executedStages);
        for (unsigned i=0; address && i<kMaxStages; ++i) {
            StageNode node{};
            if (!ReadBytes(address,&node,sizeof(node))) return std::nullopt;
            if (node.stage) {
                std::array<unsigned char,3> bytes{};
                if (!ReadBytes(node.stage,bytes.data(),bytes.size())) return std::nullopt;
                const auto stage=static_cast<std::uint16_t>(bytes[0] | (static_cast<unsigned>(bytes[1])<<8));
                if (!out.defined.empty() && stage<=out.defined.back()) return std::nullopt;
                out.defined.push_back(stage);
                // Use the same native IsStageDone predicate as ApplyStage rather
                // than assuming a stage-definition flag equals executed history.
                if (stage!=0 && Visited(q,stage)) out.reached.push_back(stage);
            } else if (node.next) return std::nullopt;
            address=node.next;
        }
        if (address || (q->GetCurrentStageID() && !std::binary_search(out.defined.begin(),out.defined.end(),q->GetCurrentStageID())))
            return std::nullopt;
        return out;
    }

    bool Froki(RE::TESQuest* q)
    {
        auto key=FormKey::From(q);
        return key && Lower(key->file)=="skyrim.esm" && key->localID==0x18601;
    }
    bool Flag(RE::TESQuest* q, RE::QuestFlag flag)
    {
        return (static_cast<unsigned>(q->data.flags.get()) & static_cast<unsigned>(flag))!=0;
    }
    bool ProgressEligible(RE::TESQuest* q)
    {
        if (!q || q->GetType()==RE::QUEST_DATA::Type::kNone ||
            Flag(q,RE::QuestFlag::kAllowRepeatStages)) return false;
        // Native STR's own non-syncable quests, plus personal house building.
        auto key=FormKey::From(q);
        if (!key) return false;
        const auto file=Lower(key->file);
        if ((file=="skyrim.esm" && (key->localID==0x2BA16 || key->localID==0x3AC44 || key->localID==0xF2593)) ||
            (file=="dawnguard.esm" && key->localID==0x071D0) ||
            (file=="hearthfires.esm" && (key->localID==0x305D || key->localID==0x305E || key->localID==0xBE09 || key->localID==0x10BEE))) return false;
        return true;
    }
    bool OneShot(RE::TESQuest* q)
    {
        return ProgressEligible(q) && (Froki(q) || Flag(q,RE::QuestFlag::kRunOnce));

    }

    std::string RefKey(RE::TESObjectREFR* ref)
    {
        if (!ref) return {};
        if (ref==RE::PlayerCharacter::GetSingleton()) return "player";
        auto key=FormKey::From(ref);
        if (!key) return {}; // runtime references are not portable
        auto name=key->ToString();
        if (name.find_first_of(",;~^:\n\r")!=std::string::npos) return {};
        std::replace(name.begin(),name.end(),'|',';');
        return Lower(name);
    }

    // Only fully known, static reference alias sets are automatically matched.
    // Location / random / dynamically created aliases are not assumed equal.
    // For Kyne's Sacred Trials the fixed Froki alias is the verified anchor;
    // spawned guardian aliases can legitimately differ between clients.
    std::string AliasSignature(RE::TESQuest* q, bool definition=false)
    {
        if (!definition && Froki(q)) {
            return Lower(AliasKey(q,10))=="skyrim.esm|185f5" ? "froki-185f5" : "-";
        }
        std::map<unsigned,std::string> refs;
        if (q->aliases.empty()) return "none";
        if (q->aliases.size()>48) return "-";
        for (auto* alias:q->aliases) {
            if (!alias || alias->GetVMTypeID()!=RE::BGSRefAlias::VMTYPEID) return "-";
            std::string key;
            if (definition) {
                if (alias->fillType.get()!=RE::BGSBaseAlias::FILL_TYPE::kForced) return "-";
                auto* refAlias=static_cast<RE::BGSRefAlias*>(alias);
                if (refAlias->conditions) return "-";
                auto ref=refAlias->fillData.forced.forcedRef.get();
                key=RefKey(ref.get());
            } else {
                auto ref=q->GetAliasedRef(alias->aliasID).get();
                key=RefKey(ref.get());
                // Both sides may legitimately have the same empty optional
                // slot. Unresolved mandatory and dynamic aliases remain blocked.
                if (!ref && (static_cast<unsigned>(alias->flags.get()) &
                    static_cast<unsigned>(RE::BGSBaseAlias::FLAGS::kOptional))) key="empty";
            }
            if (key.empty() || !refs.emplace(alias->aliasID,std::move(key)).second) return "-";
        }
        std::string out;
        for (const auto& [id,key]:refs) {
            if (!out.empty()) out+=',';
            out+=std::format("{};{}",id,key);
        }
        return out.empty() || out.size()>1800 ? "-" : out;
    }

    struct Goal { unsigned state{}; std::string targets, registered; };
    struct Row {
        FormKey key;
        unsigned instance{}, stage{}, flags{};
        Stages history;
        std::string aliases;
        std::map<unsigned,Goal> goals;
    };
    using Rows=std::map<std::string,Row>;
    struct Remote {
        Row row;
        Clock::time_point received{}, changed{};
        std::string wire;
    };

    std::map<std::pair<STRPM::ConnectionID,std::string>,Remote> remote;
    Rows localRows;
    std::map<std::string,std::string> decisions;
    std::map<STRPM::ConnectionID,PartySnapshotRules::Assembly> assemblies;
    std::map<STRPM::ConnectionID,Clock::time_point> assemblySeen;
    std::vector<RE::ObjectRefHandle> combinedLabels;
    std::mutex guideLock;
    std::shared_ptr<const std::vector<GuidePoint>> guides;
    void PublishGuides(std::vector<GuidePoint> points)
    {
        std::scoped_lock lock(guideLock);
        guides=std::make_shared<const std::vector<GuidePoint>>(std::move(points));
    }
    std::shared_ptr<const std::vector<GuidePoint>> ReadGuides()
    {
        std::scoped_lock lock(guideLock);
        return guides;
    }
    bool reportRequested=true;
    std::set<std::tuple<RE::FormID,unsigned,unsigned,unsigned>> attempted;
    using AttemptKey=std::tuple<RE::FormID,unsigned,unsigned,unsigned>;
    std::map<AttemptKey,std::pair<unsigned,Clock::time_point>> retryStages;
    Clock::time_point nextSend{},nextApply{},nextSummary{},nextDump{};
    bool hadConnected=false;
    void RequestReport() { reportRequested=true; nextSend={}; }

    void Reset()
    {
        remote.clear(); localRows.clear(); decisions.clear(); attempted.clear(); PublishGuides({});
        assemblies.clear(); assemblySeen.clear(); combinedLabels.clear(); retryStages.clear(); reportRequested=true;
        nextSend=nextApply=nextSummary=nextDump={}; hadConnected=false;
    }

    std::vector<std::string_view> Split(std::string_view s,char separator)
    {
        std::vector<std::string_view> out;
        for (;;) {
            auto pos=s.find(separator);
            out.push_back(s.substr(0,pos));
            if (pos==std::string_view::npos) return out;
            s.remove_prefix(pos+1);
        }
    }

    std::string Encode(const Row& r)
    {
        std::string stages;
        for (auto n:r.history) { if (!stages.empty()) stages+=','; stages+=std::to_string(n); }
        std::string goals;
        for (const auto& [index,g]:r.goals) {
            if (!goals.empty()) goals+='~';
            goals+=std::format("{}:{}:{}:{}",index,g.state,g.targets,g.registered);
        }
        return std::format("{}|{}|{}|{}|{}|{}|{}",r.key.ToString(),r.instance,r.stage,r.flags,
            stages.empty()?"-":stages,r.aliases,goals.empty()?"-":goals);
    }

    std::optional<Row> Decode(std::string_view line)
    {
        if (line.empty() || line.size()>kMaxRow) return std::nullopt;
        auto f=SplitFields(line);
        if (f.size()!=8) return std::nullopt;
        auto key=FormKey::Parse(f[0],f[1]);
        if (!key) return std::nullopt;
        Row row{*key};
        if (!BetaRules::Read(f[2],row.instance) || !BetaRules::Read(f[3],row.stage) || row.stage>65535 ||
            !BetaRules::Read(f[4],row.flags) || row.flags>63 || f[6].empty() || f[6].size()>1800) return std::nullopt;
        if (f[5]!="-") {
            for (auto v:Split(f[5],',')) {
                std::uint16_t stage{};
                if (!BetaRules::Read(v,stage) || row.history.size()>=kMaxStages ||
                    (!row.history.empty() && stage<=row.history.back())) return std::nullopt;
                row.history.push_back(stage);
            }
        }
        if ((row.flags&kHistoryValid) && row.stage && !std::binary_search(row.history.begin(),row.history.end(),static_cast<std::uint16_t>(row.stage)))
            return std::nullopt;
        row.aliases=f[6];
        if (f[7]!="-") {
            for (auto v:Split(f[7],'~')) {
                auto g=Split(v,':');
                unsigned n{}, state{};
                if (g.size()!=4 || !BetaRules::Read(g[0],n) || n>65535 ||
                    !BetaRules::Read(g[1],state) || (state!=1 && state!=3 && state!=5) ||
                    g[2].empty() || g[2].size()>700 || g[3].empty() || g[3].size()>700 || row.goals.size()>=128 ||
                    !row.goals.emplace(n,Goal{state,std::string(g[2]),std::string(g[3])}).second) return std::nullopt;
            }
        }
        const bool displayed=std::any_of(row.goals.begin(),row.goals.end(),[](const auto& g){return g.second.state==1;});
        if (displayed!=static_cast<bool>(row.flags&kDisplayed)) return std::nullopt;
        return row;
    }

    std::string TargetSignature(RE::TESQuest* q, RE::BGSQuestObjective* o)
    {
        if (!o->numTargets) return "none";
        auto targets=Journal::Targets(q,o);
        if (targets.empty() || targets.size()>700 || targets.find_first_of("|~:\n\r")!=std::string::npos) return "-";
        return targets;
    }

    // Only the engine's active registry is evidence that a conditional
    // target really belongs on the peer's map. An alias alone is not evidence.
    std::string RegisteredSignature(RE::PlayerCharacter* player, RE::TESQuest* q, RE::BGSQuestObjective* o)
    {
        if (!player || !q->IsActive() || !o->targets || o->numTargets>Journal::kMaxTargets) return "-";
        std::set<std::string> tokens;
        for (std::uint32_t i=0;i<o->numTargets;++i) {
            auto* target=o->targets[i];
            if (!target || !Journal::Markers::Registered(player,q,target)) continue;
            auto ref=q->GetAliasedRef(target->alias).get();
            if (!ref || ref.get()==player || ref->IsDeleted() || ref->IsDisabled()) continue;
            auto key=RefKey(ref.get());
            if (!key.empty() && key!="player") tokens.insert(std::format("{};{}",target->alias,key));
        }
        std::string out;
        for (const auto& token:tokens) { if (!out.empty()) out+=','; out+=token; }
        return out.empty() || out.size()>700 ? "-" : out;
    }

    bool ContainsToken(std::string_view list, std::string_view token)
    {
        if (list=="-" || list=="none") return false;
        const auto parts=Split(list,',');
        return std::find(parts.begin(),parts.end(),token)!=parts.end();
    }

    bool MissingPeerMarker(std::string_view here, std::string_view peer)
    {
        if (peer=="-" || peer=="none") return false;
        for (auto item:Split(peer,',')) if (!ContainsToken(here,item)) return true;
        return false;
    }

    // Only request the native objective refresh when the peer has an actual
    // registered target and that exact alias resolves to the same local ref.
    bool CanRefreshMarker(RE::PlayerCharacter* player, RE::TESQuest* q, RE::BGSQuestObjective* o,
        std::string_view peer)
    {
        if (peer=="-" || !q->IsActive() || !o->targets || o->numTargets>Journal::kMaxTargets) return false;
        for (std::uint32_t i=0;i<o->numTargets;++i) {
            auto* target=o->targets[i];
            if (!target || Journal::Markers::Registered(player,q,target)) continue;
            auto ref=q->GetAliasedRef(target->alias).get();
            if (!ref || ref.get()==player || ref->IsDeleted() || ref->IsDisabled()) continue;
            auto key=RefKey(ref.get());
            if (!key.empty() && ContainsToken(peer,std::format("{};{}",target->alias,key))) return true;
        }
        return false;
    }

    // Actual player journal entries; the scroll position, tracking flag and
    // quest type do not determine inclusion. Old radiant instances are not
    // treated as active quests in the current playthrough.
    Rows Collect()
    {
        Rows rows;
        auto* player=RE::PlayerCharacter::GetSingleton();
        if (!player) return rows;
        auto& journal=player->GetPlayerRuntimeData().objectives;
        if (journal.size()>kMaxJournal) return rows;
        for (const auto& inst:journal) {
            auto* o=inst.Objective;
            auto* q=o ? o->ownerQuest : nullptr;
            auto state=static_cast<unsigned>(inst.InstanceState);
            if (!q || (state!=1 && state!=3 && state!=5) || inst.instanceID!=q->currentInstanceID ||
                !Journal::Allowed(q)) continue;
            auto key=FormKey::From(q);
            if (!key) continue;
            auto name=Lower(key->ToString());
            auto found=rows.find(name);
            if (found==rows.end()) {
                auto h=ReadHistory(q);
                unsigned flags=(q->IsEnabled() && q->IsRunning()?kRunning:0) |
                    (q->IsCompleted()?kComplete:0) | (Flag(q,RE::QuestFlag::kFailed)?kFailed:0) |
                    (q->IsActive()?kTracked:0) | (h?kHistoryValid:0);
                found=rows.emplace(name,Row{*key,inst.instanceID,q->GetCurrentStageID(),flags,
                    h?std::move(h->reached):Stages{},AliasSignature(q),{}}).first;
            }
            if (found->second.goals.size()>=128) continue;
            found->second.goals.insert_or_assign(o->index,Goal{state,TargetSignature(q,o),state==1?RegisteredSignature(player,q,o):"-"});
        }
        for (auto& [name,r]:rows)
            if (std::any_of(r.goals.begin(),r.goals.end(),[](const auto& g){return g.second.state==1;})) r.flags|=kDisplayed;
        return rows;
    }

    bool Enabled()
    {
        const auto& cfg=Settings::Get();
        return cfg.mergeQuestJournal && cfg.syncQuests && cfg.catchUpOnJoin && Net::IsConnected() && State::inGame;
    }

    void Report(const std::string& key,std::string detail)
    {
        if (decisions.contains(key) && decisions[key]==detail) return;
        if (decisions.size()>kMaxJournal) decisions.clear();
        decisions[key]=detail;
        SKSE::log::info("[PARTYJOURNAL] {} {}",key,detail);
    }

    // MERGE4 is an atomic, chunked snapshot. A partial or malformed snapshot
    // must not erase the old journal or feed stage updates.
    void Receive(std::string_view payload,const Net::Incoming& in)
    {
        if (!Enabled() || !in.sender || in.sender==Net::Connection() || payload.size()>16000) return;
        const auto sep=payload.find('\n');
        if (sep==payload.npos) return;
        auto header=SplitFields(payload.substr(0,sep));
        std::uint64_t serial{};unsigned index{},total{};
        if (header.size()!=4 || header[0]!="MERGE4" ||
            !BetaRules::Read(header[1],serial) || !BetaRules::Read(header[2],index) ||
            !BetaRules::Read(header[3],total)) return;
        const auto now=Clock::now();
        if (!assemblies.contains(in.sender) && assemblies.size()>=16) return;
        assemblySeen[in.sender]=now;
        auto complete=assemblies[in.sender].Accept(serial,index,total,payload.substr(sep+1));
        if (!complete) return;
        Rows parsed;
        for (const auto& body:*complete) {
            if (body.empty()) continue;
            for (auto line:Split(body,'\n')) {
                auto row=Decode(line);
                if (!row || parsed.size()>=kMaxJournal) {
                    Report("wire",std::format("rejected malformed snapshot sender={} serial={} line length={} fields={}",in.sender,serial,line.size(),SplitFields(line).size()));
                    return;
                }
                auto name=Lower(row->key.ToString());
                if (!parsed.emplace(name,std::move(*row)).second) {
                    Report("wire",std::format("rejected duplicate snapshot row {}",name)); return;
                }
            }
        }
        // Replace only this sender's records, preserving stabilisation timestamps
        // for unchanged rows. An empty complete snapshot removes stale goals.
        std::erase_if(remote,[&](const auto& v){return v.first.first==in.sender && !parsed.contains(v.first.second);});
        for (auto& [name,row]:parsed) {
            auto key=std::make_pair(in.sender,name);
            auto wire=Encode(row);
            auto found=remote.find(key);
            if (found!=remote.end() && found->second.wire==wire) found->second.received=now;
            else if (found!=remote.end() || remote.size()<kMaxJournal)
                remote.insert_or_assign(std::move(key),Remote{std::move(row),now,now,std::move(wire)});
        }
        Report("peer snapshot "+std::to_string(in.sender),std::format("complete rows={}",parsed.size()));
    }

    void Send(const Rows& rows)
    {
        std::vector<std::string> chunks(1);
        unsigned count=0, skipped=0, failed=0;
        for (const auto& [key,row]:rows) {
            auto line=Encode(row);
            if (line.size()>kMaxRow || line.find('\n')!=std::string::npos || !Decode(line)) {
                ++skipped; Report(key,"not exported: invalid or oversized row"); continue;
            }
            if (chunks.back().size()+line.size()+1>PartySnapshotRules::maxBody) {
                if (chunks.size()>=PartySnapshotRules::maxChunks) { ++skipped; continue; }
                chunks.emplace_back();
            }
            if (!chunks.back().empty()) chunks.back()+='\n';
            chunks.back()+=line;
            ++count;
        }
        const auto serial=static_cast<std::uint64_t>(Clock::now().time_since_epoch().count());
        for (std::size_t i=0;i<chunks.size();++i)
            if (!Net::Broadcast(kChannel,std::format("MERGE4|{}|{}|{}\n{}",serial,i,chunks.size(),chunks[i]))) ++failed;
        Report("snapshot",std::format("local journal records={} exported={} omitted={} chunks={} failed={}",rows.size(),count,skipped,chunks.size(),failed));
    }

    std::string CleanColumn(std::string s)
    {
        for (auto& c:s) if (c=='\t' || c=='\r' || c=='\n') c=' ';
        return s;
    }

    std::string Describe(const Row* r)
    {
        if (!r) return "ABSENT";
        std::string history,goals;
        for (auto v:r->history) { if (!history.empty()) history+=','; history+=std::to_string(v); }
        for (const auto& [n,g]:r->goals) { if (!goals.empty()) goals+=';'; goals+=std::format("{}={} (targets:{}, registered:{})",n,g.state,g.targets,g.registered); }
        return std::format("stage={} instance={} running={} complete={} failed={} tracked={} historyValid={} [{}] goals [{}] aliases={}",
            r->stage,r->instance,(r->flags&kRunning)!=0,(r->flags&kComplete)!=0,(r->flags&kFailed)!=0,
            (r->flags&kTracked)!=0,(r->flags&kHistoryValid)!=0,history,goals,r->aliases);
    }

    void Dump()
    {
        auto folder=SKSE::log::log_directory();
        if (!folder) return;
        auto path=*folder/"TogetherSync-PartyJournal.tsv";
        std::ofstream out(path,std::ios::binary|std::ios::trunc);
        if (!out) { SKSE::log::warn("[PARTYJOURNAL] could not open report"); return; }
        out<<"\xEF\xBB\xBFQuest\tEditorID\tFormKey\tPeerConnection\tLocal\tPeer\tStatus\tDecision\tPeerAgeMs\tPeerSnapshot\n";
        // Sort by actual title, then stable plugin + local FormID, independent of
        // journal order and tracking. Include all displayed/completed/failed rows.
        struct Entry { std::string title,editor,key; STRPM::ConnectionID peer{}; const Row* here{}; const Row* there{}; };
        std::vector<Entry> rows;
        std::set<std::string> seen;
        auto add=[&](const std::string& k,STRPM::ConnectionID peer,const Row* here,const Row* there){
            const auto* r=here?here:there;
            auto* q=r->key.Resolve<RE::TESQuest>();
            const auto* editor=q?q->GetFormEditorID():nullptr;
            rows.push_back({FormName(q),editor?editor:"",k,peer,here,there});
        };
        for (const auto& [id,r]:remote) {
            auto here=localRows.find(id.second);
            add(id.second,id.first,here==localRows.end()?nullptr:&here->second,&r.row);
            seen.insert(id.second);
        }
        for (const auto& [k,r]:localRows) if (!seen.contains(k)) add(k,0,&r,nullptr);
        std::sort(rows.begin(),rows.end(),[](const auto& a,const auto& b){
            return std::make_tuple(Lower(a.title),a.key,a.peer)<std::make_tuple(Lower(b.title),b.key,b.peer);
        });
        for (const auto& e:rows) {
            const char* status=!e.here?"PEER_ONLY":!e.there?"LOCAL_ONLY":
                e.here->stage!=e.there->stage || e.here->history!=e.there->history?"STAGE_DIFF":
                Encode(*e.here)!=Encode(*e.there)?"OBJECTIVE_OR_TRACKING_DIFF":"MATCH";
            const auto remoteIt=remote.find(std::make_pair(e.peer,e.key));
            const auto age=remoteIt==remote.end() ? -1LL :
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-remoteIt->second.received).count());
            const char* snapshot=age<0?"absent":age>PartySnapshotRules::applyFreshness.count()?"cached":"fresh";
            out<<CleanColumn(e.title)<<'\t'<<CleanColumn(e.editor)<<'\t'<<e.key<<'\t'<<e.peer<<'\t'
               <<CleanColumn(Describe(e.here))<<'\t'<<CleanColumn(Describe(e.there))<<'\t'<<status<<'\t'
               <<CleanColumn(std::string_view(status)=="MATCH"?"":
                   decisions.contains(e.key)?decisions.at(e.key):
                   !e.there?"no journal row received from the peer":
                   !e.here?"no local journal row; not applied yet":
                   "difference observed; no decision recorded")<<'\t'<<age<<'\t'<<snapshot<<'\n';
        }
        if (out) SKSE::log::info("[PARTYJOURNAL] alphabetical comparison written: {} rows (TogetherSync-PartyJournal.tsv)",rows.size());
    }

    // Independent fallback for portable targets of a tracked peer quest.
    // These are HUD labels only, not quest instances or native map registrations.
    void RefreshLabels()
    {
        combinedLabels=Journal::Markers::labels;
        if (!Settings::Get().partyQuestTargetLabels || !Settings::Get().questTargetLabels || !Enabled()) return;
        auto* player=RE::PlayerCharacter::GetSingleton();
        if (!player) return;
        std::set<RE::FormID> added;
        for(const auto& h:combinedLabels) if(auto ref=h.get()) added.insert(ref->GetFormID());
        for(const auto& [id,r]:remote) {
            if (combinedLabels.size()>=128 || Clock::now()-r.received>12s ||
                !(r.row.flags&kRunning) || !(r.row.flags&kTracked)) continue;
            // Do not show a different branch of a locally completed/failed quest.
            auto* q=r.row.key.Resolve<RE::TESQuest>();
            if (!Journal::Allowed(q) || q->IsCompleted() || Flag(q,RE::QuestFlag::kFailed)) continue;
            for(const auto& [n,g]:r.row.goals) {
                if (g.state!=1) continue;
                // Keep the unconditional portable fallback, and add targets
                // confirmed in the peer's native registry even if conditional.
                auto candidates=g.targets=="-" || g.targets=="none" ? g.registered :
                    g.registered=="-" ? g.targets : g.targets+","+g.registered;
                if (candidates=="-" || candidates=="none") continue;
                for(auto target:Split(candidates,',')) {
                    auto f=Split(target,';');
                    unsigned slot{};
                    if(f.size()!=3 || combinedLabels.size()>=128 || !BetaRules::Read(f[0],slot)) continue;
                    bool unconditional=false, defined=false;
                    for(auto* o:q->objectives) {
                        if(!o || o->index!=n || !o->targets || o->numTargets>Journal::kMaxTargets) continue;
                        for(std::uint32_t j=0;j<o->numTargets;++j) {
                            auto* t=o->targets[j];
                            if(t && t->alias==slot) {
                                defined=true;
                                if (!static_cast<bool>(t->conditions)) unconditional=true;
                            }
                        }
                    }
                    if(!defined || (!unconditional && !ContainsToken(g.registered,target))) continue;
                    auto key=FormKey::Parse(f[1],f[2]);
                    auto* ref=key?key->Resolve<RE::TESObjectREFR>():nullptr;
                    if(ref && ref!=player && !ref->IsDeleted() && !ref->IsDisabled() && ref->Is3DLoaded() &&
                        ref->GetPosition().GetDistance(player->GetPosition())<6000.f && added.insert(ref->GetFormID()).second)
                        combinedLabels.push_back(ref->CreateRefHandle());
                }
            }
        }
    }

#include "PartyGuides.inl"

    // Read-only evidence from both actual journal instances. A missing
    // fingerprint does not mean aliases disagree; use exact portable goals
    // for the reviewed cases, never if any common known target differs.
    bool KnownTarget(std::string_view s) { return s!="-" && s!="none" && !s.empty(); }
    bool ConflictingGoals(const Row& here,const Row& there)
    {
        for (const auto& [n,g]:here.goals) {
            const auto other=there.goals.find(n);
            if (other!=there.goals.end() && KnownTarget(g.targets) && KnownTarget(other->second.targets) &&
                g.targets!=other->second.targets) return true;
        }
        return false;
    }
    bool MatchingGoals(const Row& here,const Row& there)
    {
        bool positive=false;
        for (const auto& [n,g]:here.goals) {
            auto it=there.goals.find(n);
            if (it==there.goals.end() || !KnownTarget(g.targets) || !KnownTarget(it->second.targets)) continue;
            if (g.targets!=it->second.targets) return false;
            positive=true;
        }
        return positive;
    }
    bool IsKey(const FormKey& key,std::string_view file,unsigned id)
    { return Lower(key.file)==file && key.localID==id; }
    bool ReviewedProgress(const FormKey& k)
    {
        return IsKey(k,"skyrim.esm",0xD7939) || IsKey(k,"skyrim.esm",0x94E3F) ||
            IsKey(k,"ccbgssse059-ba_dragonplate.esl",0x824) ||
            IsKey(k,"ccbgssse064-ba_elven.esl",0x819);
    }
    bool ReviewedTerminal(const Row& p)
    {
        return (IsKey(p.key,"skyrim.esm",0xD19B9) && p.stage==255) ||
            (IsKey(p.key,"skyrim.esm",0x9380B) && p.stage==255) ||
            (IsKey(p.key,"skyrim.esm",0xC7D1C) && p.stage==200) ||
            (IsKey(p.key,"ccbgssse068-bloodfall.esl",0x80D) && p.stage==200);
    }
    bool TerminalEvidence(const Row& here,const Row& peer)
    {
        if (!ReviewedTerminal(peer) || (peer.flags&kDisplayed) || (peer.flags&kFailed) ||
            ((peer.flags&kRunning) && !(peer.flags&kComplete))) return false;
        bool found=false;
        for (const auto& [n,g]:here.goals) {
            auto other=peer.goals.find(n);
            if (other!=peer.goals.end() && KnownTarget(g.targets) && KnownTarget(other->second.targets) &&
                g.targets!=other->second.targets) return false;
            if (g.state!=1) continue;
            if (other==peer.goals.end() || other->second.state!=3) return false;
            found=true;
        }
        return found;
    }
    bool DefinedTargetEvidence(RE::TESQuest* q,const Row& peer)
    {
        bool positive=false;
        for (auto* o:q->objectives) {
            if (!o) continue;
            auto it=peer.goals.find(o->index);
            if (it==peer.goals.end() || it->second.state!=1) continue;
            const auto signature=TargetSignature(q,o);
            if (!KnownTarget(signature) || !KnownTarget(it->second.targets)) continue;
            if (signature!=it->second.targets) return false;
            positive=true;
        }
        return positive;
    }

    bool ReviewedFresh(const FormKey& k)
    {
        return IsKey(k,"skyrim.esm",0x94E3F) || IsKey(k,"ccbgssse064-ba_elven.esl",0x819);
    }
    // A missing quest has no resolved runtime aliases. Compare the peer's
    // displayed objective against forced reference definitions, rather than
    // requiring every auxiliary alias in the quest to be filled.
    bool ForcedTargetEvidence(RE::TESQuest* q,const Row& peer)
    {
        bool positive=false;
        for (auto* o:q->objectives) {
            if (!o || !o->targets || o->numTargets>Journal::kMaxTargets) continue;
            const auto it=peer.goals.find(o->index);
            if (it==peer.goals.end() || it->second.state!=1 || !KnownTarget(it->second.targets)) continue;
            for (std::uint32_t j=0;j<o->numTargets;++j) {
                auto* target=o->targets[j];
                if (!target || static_cast<bool>(target->conditions)) continue;
                for (auto* alias:q->aliases) {
                    if (!alias || alias->aliasID!=target->alias ||
                        alias->GetVMTypeID()!=RE::BGSRefAlias::VMTYPEID ||
                        alias->fillType.get()!=RE::BGSBaseAlias::FILL_TYPE::kForced) continue;
                    auto* refAlias=static_cast<RE::BGSRefAlias*>(alias);
                    if (refAlias->conditions) continue;
                    auto ref=refAlias->fillData.forced.forcedRef.get();
                    auto key=RefKey(ref.get());
                    if (key.empty() || key=="player") continue;
                    if (!ContainsToken(it->second.targets,std::format("{};{}",target->alias,key))) return false;
                    positive=true;
                }
            }
        }
        return positive;
    }

    bool SafeStart(RE::TESQuest* q,const Row& peer)
    {
        using Type=RE::QUEST_DATA::Type;
        // Do not bypass main/faction/radiant/story-manager prerequisites.
        const bool reviewed=ReviewedFresh(peer.key);
        if ((!ProgressEligible(q) && !reviewed) || !Settings::Get().syncQuestStarts ||
            (!reviewed && q->GetType()!=Type::kSideQuest && q->GetType()!=Type::kMiscellaneous) ||
            q->eventID!=RE::QuestEvent::kNone || q->StartsEnabled() || q->alreadyRun ||
            static_cast<bool>(q->objConditions) || static_cast<bool>(q->storyManagerConditions)) return false;
        auto definition=AliasSignature(q,true);
        return (definition!="-" && peer.aliases==definition) || (reviewed && ForcedTargetEvidence(q,peer));
    }

    bool Start(RE::TESQuest* q)
    {
        if (!attempted.emplace(q->GetFormID(),q->currentInstanceID,0,0).second) return false;
        {
            std::scoped_lock lock(g_echoLock);
            g_appliedStarts.insert(q->GetFormID());
        }
        if (!q->Start()) { ConsumeStartEcho(q->GetFormID()); return false; }
        SKSE::log::info("[PARTYJOURNAL] started compatible missing quest {}",FormName(q));
        return true;
    }

    // Display and tracking are separate from running quest fragments. A
    // completed or failed objective is never displayed as unfinished.
    bool RepairGoals(RE::TESQuest* q,const Row& peer,const std::string& key, bool sameAliases)
    {
        if (!(peer.flags&kRunning) || !q->IsEnabled() || q->IsCompleted() ||
            q->GetCurrentStageID()!=peer.stage || q->currentInstanceID!=peer.instance) return false;
        unsigned actions=0; bool matchedGoal=false;
        auto* player=RE::PlayerCharacter::GetSingleton();
        if (!player) return false;
        const auto& journal=player->GetPlayerRuntimeData().objectives;
        if (journal.size()>kMaxJournal) return false;
        for (const auto& [n,g]:peer.goals) {
            if (actions>=2) break;
            for (auto* o:q->objectives) {
                if (!o || o->index!=n) continue;
                const auto state=static_cast<unsigned>(o->state.get());
                const auto inst=std::find_if(journal.begin(),journal.end(),[&](const auto& entry){
                    return entry.Objective==o && entry.instanceID==peer.instance &&
                        static_cast<unsigned>(entry.InstanceState)!=0;
                });
                const bool present=inst!=journal.end();
                const bool displayed=present && static_cast<unsigned>(inst->InstanceState)==1 && state==1;
                const auto targets=TargetSignature(q,o);
                const bool exact=g.targets!="-" && targets==g.targets;
                if (PartyJournalRules::CanCompleteGoal(state,g.state,exact && (sameAliases || KnownTarget(targets)),displayed) &&
                    attempted.emplace(q->GetFormID(),peer.instance,peer.stage,0x30000u+n).second) {
                    ObjectiveCall(q,"SetObjectiveCompleted",static_cast<int>(n),true);
                    SKSE::log::info("[PARTYJOURNAL] requested completion of confirmed objective {} index {}",key,n);
                    ++actions;
                    break;
                }
                if (g.state!=1 || (state!=0 && state!=1)) break;
                // Tracking is local presentation, not a transfer of an alias.
                // Same current objective/history is sufficient to activate it.
                if (displayed) matchedGoal=true;
                if (!present && exact && (sameAliases || KnownTarget(targets)) &&
                    attempted.emplace(q->GetFormID(),peer.instance,peer.stage,n+2).second) {
                    ObjectiveCall(q,"SetObjectiveDisplayed",static_cast<int>(n),true,state==1);
                    SKSE::log::info("[PARTYJOURNAL] requested missing displayed objective {} index {}",key,n);
                    ++actions;
                    matchedGoal=true;
                } else if (displayed && (peer.flags&kTracked) && Settings::Get().shareJournalTracking &&
                    Settings::Get().restoreQuestMarkers && CanRefreshMarker(player,q,o,g.registered) &&
                    attempted.emplace(q->GetFormID(),peer.instance,peer.stage,0x20000u+n).second) {
                    // Let Skyrim evaluate conditions and rebuild its own target
                    // list. Never insert a conditional target or overwrite aliases.
                    ObjectiveCall(q,"SetObjectiveDisplayed",static_cast<int>(n),true,true);
                    ObjectiveCall(q,"SetActive",true);
                    SKSE::log::info("[PARTYJOURNAL] requested native marker refresh {} index {}",key,n);
                    ++actions;
                }
                break;
            }
        }
        if (matchedGoal && actions<2 && Settings::Get().shareJournalTracking && (peer.flags&kTracked) && !q->IsActive() &&
            attempted.emplace(q->GetFormID(),peer.instance,peer.stage,1).second) {
            ObjectiveCall(q,"SetActive",true);
            ++actions;
        }
        return actions!=0;
    }

    void Tick()
    {
        if (!Enabled()) {
            if (hadConnected) Reset();
            return;
        }
        hadConnected=true;
        const auto now=Clock::now();
        // Wait for safe gameplay, not menus or an active dialogue/scene.
        auto* player=RE::PlayerCharacter::GetSingleton();
        if (!player || !Journal::Markers::SafeMenu() || player->IsInCombat()) return;
        if (now<nextSend && now<nextApply) return;
        // The sender pauses snapshots in dialogue, menus and combat. Keep the last
        // complete journal; the 6.5 s freshness check below still guards applying.
        std::erase_if(remote,[&](const auto& pair){return !PartySnapshotRules::RetainForReport(now-pair.second.received);});
        if (now>=nextSend) {
            nextSend=now+8s; localRows=Collect(); Send(localRows);
            if (!remote.empty() && (reportRequested || now>=nextDump)) {
                Dump(); reportRequested=false; nextDump=now+30s;
            }
        }
        // Native engine markers only; no custom map/HUD overlay.
        const auto& local=localRows;
        std::erase_if(assemblySeen,[&](const auto& pair){
            if (PartySnapshotRules::RetainForReport(now-pair.second)) return false;
            assemblies.erase(pair.first); return true;
        });
        if (now>=nextSummary) {
            nextSummary=now+15s;
            std::set<std::string> peers;
            for (const auto& [key,r]:remote) if (r.row.flags&kDisplayed) peers.insert(key.second);
            unsigned missing=0,localOnly=0,localActive=0;
            for (const auto& p:peers) if (!local.contains(p) || !(local.at(p).flags&kDisplayed)) ++missing;
            for (const auto& [k,r]:local) if (r.flags&kDisplayed) { ++localActive; if (!peers.contains(k)) ++localOnly; }
            unsigned fresh=0, cached=0;
            for (const auto& [key,r]:remote) {
                if (PartySnapshotRules::IsFresh(now-r.received)) ++fresh;
                else ++cached;
            }
            Report("comparison",std::format("local active={} peer active={} missing here={} local only={} freshRows={} cachedRows={}",localActive,peers.size(),missing,localOnly,fresh,cached));
        }
        if (Settings::Get().mergeJournalReportOnly || now<nextApply) return;
        nextApply=now+2s;
        for (const auto& [id,r]:remote) {
            // Do not act on old packets or before the vanilla sync has had a
            // chance to process the same quest event.
            if (!PartySnapshotRules::CanApply(now-r.received,now-r.changed)) continue;
            const auto& p=r.row;
            if (!(p.flags&kHistoryValid)) { Report(id.second,"peer history could not be verified; unchanged"); continue; }
            auto* q=p.key.Resolve<RE::TESQuest>();
            if (!Journal::Allowed(q)) { Report(id.second,"not merged: missing local form or configured blocklist"); continue; }
            if (Busy(q)) { Report(id.second,"not merged: active quest scene or startup"); continue; }
            const auto cached=local.find(id.second);
            if (cached!=local.end() && q->GetCurrentStageID()==p.stage &&
                q->currentInstanceID==p.instance && cached->second.history==p.history &&
                (!(p.flags&kTracked) || q->IsActive()) &&
                std::all_of(p.goals.begin(),p.goals.end(),[&](const auto& g){
                    auto it=cached->second.goals.find(g.first);
                    if (g.second.state==3 && it!=cached->second.goals.end() && it->second.state==1) return false;
                    return g.second.state!=1 || (it!=cached->second.goals.end() && it->second.state==1 &&
                        it->second.targets==g.second.targets &&
                        !MissingPeerMarker(it->second.registered,g.second.registered));
                })) continue;
            auto history=ReadHistory(q);
            if (!history || !std::includes(history->defined.begin(),history->defined.end(),p.history.begin(),p.history.end())) {
                Report(id.second,"stage definitions/history unavailable; unchanged");
                continue;
            }
            const auto aliases=AliasSignature(q);
            const bool fullAliasMatch=aliases!="-" && aliases==p.aliases;
            const bool bothKnown=aliases!="-" && p.aliases!="-";
            const bool reviewedProgress=ReviewedProgress(p.key);
            const bool terminalEvidence=cached!=local.end() && TerminalEvidence(cached->second,p);
            const bool goalEvidence=cached!=local.end() && MatchingGoals(cached->second,p);
            const bool conflicting=cached!=local.end() && ConflictingGoals(cached->second,p);
            const bool compatible=!conflicting && (fullAliasMatch || terminalEvidence || (!bothKnown &&
                ((reviewedProgress && (goalEvidence || DefinedTargetEvidence(q,p))) || (OneShot(q) && goalEvidence))));
            const bool sameInstance=q->currentInstanceID==p.instance;
            const bool running=q->IsEnabled() && q->IsRunning();
            const bool terminal=q->IsCompleted() || Flag(q,RE::QuestFlag::kFailed);
            const auto stage=q->GetCurrentStageID();
            PartyJournalRules::Local l{running,terminal,!q->alreadyRun && !running && !terminal,
                OneShot(q) || reviewedProgress || terminalEvidence,SafeStart(q,p),sameInstance,compatible,true,stage,history->reached};
            PartyJournalRules::Peer peer{static_cast<bool>(p.flags&kRunning),static_cast<bool>(p.flags&kComplete) || terminalEvidence,
                static_cast<bool>(p.flags&kFailed),static_cast<std::uint16_t>(p.stage),p.history};
            const bool replay=Settings::Get().replayQuestHistory;
            const bool singleRepeatable=replay && ProgressEligible(q) && running &&
                cached!=local.end() && (cached->second.flags&kDisplayed) && (p.flags&kDisplayed);
            // Some visible miscellaneous/rumour forms report type None;
            // limit this exception to verified cases from both journal logs.
            const auto portable=FormKey::From(q);
            const bool reviewed=portable && Lower(portable->file)=="skyrim.esm" &&
                (portable->localID==0xD055D || portable->localID==0xD789C || portable->localID==0x376EE);
            const bool seed=PartyJournalRules::CanSeedRunningJournal(l,peer,
                ProgressEligible(q) || reviewed, (p.flags&kDisplayed)!=0, replay);
            // V5: never execute a stage from a divergent history, even if it is
            // the only missing entry. Reviewed final stages require proof from
            // all currently displayed local goals and an exact history prefix.
            auto decision=PartyJournalRules::Next(l,peer,replay,singleRepeatable || seed);
            if (seed && decision.action==Action::advance)
                Report(id.second,"compatible running quest missing first journal stage; applying confirmed stage");
            auto action=decision.action;
            if (action==Action::advance) {
                const AttemptKey attempt{q->GetFormID(),p.instance,decision.stage,0};
                if (attempted.contains(attempt)) continue;
                auto& retry=retryStages[attempt];
                if (retry.first>=3 || now<retry.second) continue;
                ++retry.first;retry.second=now+8s;
                if (ApplyStage(q,decision.stage)) {
                    attempted.insert(attempt); retryStages.erase(attempt);
                    Report(id.second,std::format("applied confirmed stage {} of {} pending={} peerStage={}",decision.stage,FormName(q),decision.pending,p.stage));
                    Notify(std::format("Quest progressed: {}",FormName(q)));
                    nextSend=std::min(nextSend,now+4s);
                    return; // one script-changing operation per interval
                }
                Report(id.second,std::format("stage {} not applied; left unchanged",decision.stage));
            } else if (action==Action::start && (p.flags&kDisplayed)) {
                if (Start(q)) { nextSend=std::min(nextSend,now+4s); Notify(std::format("Shared quest started: {}",FormName(q))); return; }
                Report(id.second,"compatible start did not succeed; left unchanged");
            } else if (running && sameInstance && history->reached==p.history &&
                       stage==p.stage && !terminal) {
                if (!conflicting && RepairGoals(q,p,id.second,compatible)) return;
                const auto mine=local.find(id.second);
                if ((p.flags&kDisplayed) && (mine==local.end() || !MatchingGoals(mine->second,p) || conflicting))
                    Report(id.second,std::format("same stage/history, objectives differ: {} conflicting={} compatibleAliases={} localRow={}",
                        FormName(q),conflicting,compatible,mine!=local.end()));
            } else if ((p.flags&kDisplayed) && (!running || stage!=p.stage || !compatible || !sameInstance)) {
                Stages missing;
                std::set_difference(p.history.begin(),p.history.end(),history->reached.begin(),history->reached.end(),std::back_inserter(missing));
                Report(id.second,std::format("not merged: {} localStage={} peerStage={} running={} terminal={} oneShot={} fresh={} safeStart={} instanceMatch={} aliasesMatch={} localHistory={} peerHistory={} stagesMissingHere={} localAliases={} peerAliases={}",
                    FormName(q),stage,p.stage,running,terminal,l.oneShot,l.fresh,l.safeStart,sameInstance,compatible,history->reached.size(),p.history.size(),missing.size(),aliases,p.aliases));
            }
        }
    }
}
