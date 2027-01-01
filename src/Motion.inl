// Included inside ItemSync's anonymous namespace to share its drop registry.
using MotionClock = std::chrono::steady_clock;
constexpr char motionChannel[] = "togethersync.motion.v1";
struct Motion {
	RE::ObjectRefHandle handle;
	Transform previous{}, target{}, blendFrom{};
	MotionClock::time_point sampled{}, sent{}, expires{}, released{}, received{}, finalUntil{}, lastRender{};
	std::uint64_t owner{}, seq{};
	unsigned priority{};
	bool held{};
};
std::map<RE::FormID, Motion> moving;
std::string motionPlace;
MotionClock::time_point nextMotion{}, nextDiscovery{};
std::uint64_t motionSerial{};
QuestInboxRules::Inbox<Net::Incoming> motionInbox;
struct GrabEvent { RE::ObjectRefHandle handle; bool held; };
QuestInboxRules::Inbox<GrabEvent> grabInbox;

bool EnabledMotion()
{
	const auto& cfg = Settings::Get();
	return State::inGame && cfg.syncItems && cfg.syncMovedObjects && cfg.liveMotion;
}

bool Eligible(RE::TESObjectREFR* r)
{
	auto* player = RE::PlayerCharacter::GetSingleton();
	return player && r && !r->IsDeleted() && !r->IsDisabled() && r->Is3DLoaded() &&
		IsMovableObject(r) && !r->HasQuestObject() && PlaceOf(r) == motionPlace && player->GetPosition().GetDistance(r->GetPosition()) < 2200;
}

Motion& Track(RE::TESObjectREFR* ref)
{
	auto& m = moving[ref->GetFormID()];
	if (m.handle.get().get() != ref) {
		m = {};
		m.handle = ref->CreateRefHandle();
		m.previous = TransformOf(ref);
		m.sampled = MotionClock::now();
	}
	return m;
}

void ApplyGrabMotion(RE::TESObjectREFR* ref, bool held)
{
	if (!EnabledMotion() || !Net::IsConnected() || !ref || !IsMovableObject(ref)) return;
	auto& m = Track(ref);
	m.held = held;
    if (held) { m.received={}; m.lastRender={}; }
	m.released = MotionClock::now() + 1800ms;
	m.sent = {};
}

void GrabMotion(RE::TESObjectREFR* ref, bool held)
{
    if (!State::inGame || !Net::IsConnected() || !ref) return;
    grabInbox.Push({ref->CreateRefHandle(), held},Beta::epoch.load(),MotionClock::now());
}

void Settle(RE::TESObjectREFR* ref, const Transform& finalPose)
{
	if (auto it=moving.find(ref->GetFormID()); it!=moving.end()) {
		auto& m=it->second;
		if (m.held) return;
		m.previous=m.target=m.blendFrom=finalPose;
        m.lastRender={};
		m.received={};
		m.sampled=MotionClock::now();
		m.finalUntil=m.sampled+250ms;
	}
	ApplyTransform(ref,finalPose);
}

void ReceiveMotion(Net::Incoming&& msg)
{
	if (!State::inGame || !msg.sender || msg.payload.size() > 4096) return;
	motionInbox.Push(std::move(msg),Beta::epoch.load(),MotionClock::now());
}

void ApplyMotionPacket(const Net::Incoming& in)
{
    
		auto self = Net::Connection();
		if (!SafePhysics() || !EnabledMotion() || !self || self == in.sender || motionPlace.empty() || motionPlace != OurPlace()) return;
		std::string_view packet = in.payload;
		const auto end = packet.find('\n');
		std::uint64_t seq{};
		if (end == packet.npos || !BetaRules::Read(packet.substr(0,end), seq) || !seq) return;
		packet.remove_prefix(end+1);
		for (int i=0; i<12 && !packet.empty(); ++i) {
			auto size = packet.find('\n');
			auto f = SplitFields(packet.substr(0, size));
			packet.remove_prefix(size == packet.npos ? packet.size() : size+1);
			unsigned priority{};
			if (f.size()!=9 || !BetaRules::Read(f[0], priority) || priority<2 || priority>3) continue;
			auto t = ParseTransform(f,3);
			if (!t) continue;
			RE::TESObjectREFR* ref = nullptr;
			if (f[1]=="@") {
				auto id = ParseID(f[2]);
				std::scoped_lock lock(g_lock);
				if (id && g_items.contains(*id)) ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(g_items.at(*id).localRef);
			} else if (auto key=FormKey::Parse(f[1],f[2])) ref = key->Resolve<RE::TESObjectREFR>();
			if (!Eligible(ref) || !SafeTransform(ref,*t)) continue;
			auto& m = Track(ref);
			auto now = MotionClock::now();
			if (m.owner == in.sender && seq <= m.seq) continue;
			if (m.held || now<m.finalUntil || (m.expires > now && !BetaRules::Wins(priority,in.sender,m.priority,m.owner))) continue;
			// Interpolate from the pose actually rendered locally, not from a
            // guessed extrapolation of the remote physics simulation.
            m.blendFrom=TransformOf(ref);
            m.owner=in.sender;
            m.priority=priority;
			m.seq=seq;
			m.target=*t;
			m.received=now;
			m.expires=now+550ms;
		}
}

void MotionTick()
{
	auto now=MotionClock::now();
	if (now<nextMotion) return;
	nextMotion=now+65ms;
	if (!EnabledMotion() || !SafePhysics()) {
        motionInbox.Clear();
        // Keep local grab events until the same stable cell is ready, but never
        // replay stale network poses after a menu or loading screen.
        moving.clear(); motionPlace.clear(); return;
    }
	auto place=OurPlace();
	if (place!=motionPlace) { moving.clear(); motionPlace=place; nextDiscovery={}; }
	auto* player=RE::PlayerCharacter::GetSingleton();
	auto* tes=RE::TES::GetSingleton();
	if (!player || !tes || place.empty()) return;
    for (auto& e:grabInbox.Take(32)) {
        if (e.epoch!=Beta::epoch || now-e.received>1500ms) continue;
        if (auto r=e.value.handle.get(); Eligible(r.get())) ApplyGrabMotion(r.get(),e.value.held);
    }
    for (auto& e:motionInbox.Take(24)) {
        if (e.epoch==Beta::epoch && now-e.received<350ms) ApplyMotionPacket(e.value);
    }
    if (now>=nextDiscovery) {
        nextDiscovery=now+400ms;
        std::erase_if(moving,[&](const auto& pair){
            const auto& m=pair.second;
            auto r=m.handle.get();
            return !Eligible(r.get()) || (!m.held && m.released<now && m.expires<now);
        });
    }
	const auto self=Net::Connection();
	std::string packet=std::to_string(++motionSerial);
	std::vector<Motion*> sent;
	unsigned applied=0;
	for (auto& [id,m]: moving) {
		auto r=m.handle.get();
		if (!r || r->IsDeleted() || r->IsDisabled() || !r->Is3DLoaded()) continue;
		auto t=TransformOf(r.get());
		const auto remote=m.owner && m.owner!=self && m.expires>now && !m.held;
		if (remote) {
            // Smooth using the current branch's native 3D/physics transform.
            // Limit native corrections per tick and keep the normal network
            // rate limits and ownership leases unchanged.
            if (Settings::Get().smoothObjectMotion) {
                if (applied<2 && m.received!=MotionClock::time_point{} &&
                    now-m.received<300ms && now-m.lastRender>=65ms && Eligible(r.get())) {
                    const float elapsed=std::chrono::duration<float,std::milli>(now-m.received).count();
                    const auto alpha=MotionRules::Alpha(elapsed);
                    Transform goal=m.target;
                    if (alpha<1.f) {
                        const auto& a=m.blendFrom;const auto& b=m.target;
                        goal.pos={MotionRules::Axis(a.pos.x,b.pos.x,alpha),
                                  MotionRules::Axis(a.pos.y,b.pos.y,alpha),
                                  MotionRules::Axis(a.pos.z,b.pos.z,alpha)};
                        goal.angle={MotionRules::Angle(a.angle.x,b.angle.x,alpha),
                                    MotionRules::Angle(a.angle.y,b.angle.y,alpha),
                                    MotionRules::Angle(a.angle.z,b.angle.z,alpha)};
                    }
                    ApplyTransform(r.get(),goal);
                    ++applied;
                    m.lastRender=now;
                    if (alpha>=1.f) m.received={};
                }
            } else if (applied<2 && now-m.received < 220ms && now-m.sent >= 65ms && Eligible(r.get())) {
                auto goal=m.target;
                if (now-m.received < 90ms) goal.pos=t.pos+(goal.pos-t.pos)*0.65f;
                ApplyTransform(r.get(),goal);
                ++applied;
                if (now-m.received >= 90ms) m.received={};
                m.sent=now;
            }
			m.previous=t;
			m.sampled=now;
			continue;
		}
		if (now-m.sampled<60ms || sent.size()>=12) continue;
		auto delta=t.pos.GetDistance(m.previous.pos);
		auto speed=delta/std::chrono::duration<float>(now-m.sampled).count();
		const bool changed=delta>0.6f || t.angle.GetDistance(m.previous.angle)>0.03f;
		if (!changed && !m.held) continue;
		if (now-m.sent<std::chrono::milliseconds(BetaRules::Interval(m.held,speed))) continue;
		const unsigned priority=m.held?3u:m.released>now?2u:1u;
		if (priority==1) continue;
		std::string key;
		{
			std::scoped_lock lock(g_lock);
			if (g_byRef.contains(id)) key=std::format("@|{}",g_byRef.at(id));
		}
		if (key.empty()) {
			auto k=FormKey::From(r.get());
			if (!k) continue;
			key=k->ToString();
		}
		auto line=std::format("\n{}|{}|{}",priority,key,Format(t));
		if (packet.size()+line.size()>1400) break;
		packet+=line;
		m.previous=t;
		m.sampled=now;
		m.owner=self;
		m.priority=priority;
		m.expires=now+300ms;
		sent.push_back(&m);
	}
	if (!sent.empty() && Net::Broadcast(motionChannel,packet,STRPM::kNone))
		for (auto* m:sent) m->sent=now;
}
