#include "PowerNetwork.h"
#include "../Components/Components.h"
#include "../Components/PowerComponent.h"
#include "../Game/FuelDatabase.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <cstring>

namespace {
size_t Mix(size_t h, size_t v) { return (h ^ v) * 1099511628211ull; }
size_t Bits(float f) {
    int32_t i;
    std::memcpy(&i, &f, sizeof(i));
    return (size_t)(uint32_t)i;
}
glm::vec3 HalfExtentsOf(entt::registry &registry, entt::entity e) {
    if (auto *b = registry.try_get<BoundsComponent>(e)) return b->halfExtents;
    return glm::vec3(0.5f);
}
} // namespace

void PowerNetwork::BallPositions(glm::vec3 position, const glm::quat &rotation, glm::vec3 out[2]) {
    out[0] = position + rotation * BALL_LEFT;
    out[1] = position + rotation * BALL_RIGHT;
}

bool PowerNetwork::InSupplyArea(glm::vec3 pole, glm::vec3 machine, glm::vec3 half) {
    // Footprint overlaps the supply square (touching edges don't count)
    return std::abs(machine.x - pole.x) < SUPPLY_HALF + half.x - 1e-3f &&
           std::abs(machine.z - pole.z) < SUPPLY_HALF + half.z - 1e-3f;
}

void PowerNetwork::WirePair(const glm::vec3 a[2], const glm::vec3 b[2], std::vector<Wire> &out) {
    // Two wires, paired so they don't cross
    const float straight = glm::length(a[0] - b[0]) + glm::length(a[1] - b[1]);
    const float crossed = glm::length(a[0] - b[1]) + glm::length(a[1] - b[0]);
    if (straight <= crossed) {
        out.push_back({ a[0], b[0], true });
        out.push_back({ a[1], b[1], true });
    } else {
        out.push_back({ a[0], b[1], true });
        out.push_back({ a[1], b[0], true });
    }
}

size_t PowerNetwork::Fingerprint(entt::registry &registry) const {
    size_t h = 1469598103934665603ull;
    auto poles = registry.view<TransformComponent, PowerPoleComponent>(entt::exclude<GhostComponent>);
    for (auto e : poles) {
        const auto &t = poles.get<TransformComponent>(e);
        h = Mix(h, (size_t)entt::to_integral(e));
        h = Mix(h, Bits(t.Position.x) ^ (Bits(t.Position.z) << 1) ^ (Bits(t.Rotation.y) << 2));
    }
    auto consumers = registry.view<TransformComponent, PowerConsumerComponent>(entt::exclude<GhostComponent>);
    for (auto e : consumers) {
        const auto &p = consumers.get<TransformComponent>(e).Position;
        h = Mix(h, (size_t)entt::to_integral(e) * 3u + 1u);
        h = Mix(h, Bits(p.x) ^ (Bits(p.z) << 1));
    }
    auto gens = registry.view<TransformComponent, PowerGeneratorComponent>(entt::exclude<GhostComponent>);
    for (auto e : gens) {
        const auto &p = gens.get<TransformComponent>(e).Position;
        h = Mix(h, (size_t)entt::to_integral(e) * 5u + 2u);
        h = Mix(h, Bits(p.x) ^ (Bits(p.z) << 1));
    }
    return h;
}

void PowerNetwork::Rebuild(entt::registry &registry) {
    m_Poles.clear();
    m_Machines.clear();
    m_Networks.clear();
    m_Wires.clear();
    m_MachineIndex.clear();
    m_PoleIndex.clear();

    // Poles
    auto poles = registry.view<TransformComponent, PowerPoleComponent>(entt::exclude<GhostComponent>);
    for (auto e : poles) {
        const auto &t = poles.get<TransformComponent>(e);
        PoleInfo p{ e, t.Position, {}, -1 };
        BallPositions(t.Position, t.Rotation, p.balls);
        m_PoleIndex[e] = (int)m_Poles.size();
        m_Poles.push_back(p);
    }
    const int P = (int)m_Poles.size();

    // Pole-to-pole wires: each pole's nearest few within reach; the pair is wired if either picked the other
    std::vector<std::vector<int>> links(P);
    for (int i = 0; i < P; i++) {
        std::vector<std::pair<float, int>> near;
        for (int j = 0; j < P; j++) {
            if (j == i) continue;
            glm::vec3 d = m_Poles[j].position - m_Poles[i].position;
            d.y = 0.0f;
            const float dist = glm::length(d);
            if (dist <= WIRE_REACH) near.push_back({ dist, j });
        }
        std::sort(near.begin(), near.end());
        for (int k = 0; k < (int)near.size() && k < MAX_WIRES; k++) {
            const int j = near[k].second;
            if (std::find(links[i].begin(), links[i].end(), j) == links[i].end()) links[i].push_back(j);
            if (std::find(links[j].begin(), links[j].end(), i) == links[j].end()) links[j].push_back(i);
        }
    }
    for (int i = 0; i < P; i++)
        for (int j : links[i])
            if (i < j) WirePair(m_Poles[i].balls, m_Poles[j].balls, m_Wires);

    // Networks: connected groups of poles
    for (int i = 0; i < P; i++) {
        if (m_Poles[i].network >= 0) continue;
        const int n = (int)m_Networks.size();
        m_Networks.emplace_back();
        std::vector<int> stack{ i };
        m_Poles[i].network = n;
        while (!stack.empty()) {
            const int cur = stack.back();
            stack.pop_back();
            m_Networks[n].poles++;
            for (int j : links[cur]) {
                if (m_Poles[j].network >= 0) continue;
                m_Poles[j].network = n;
                stack.push_back(j);
            }
        }
    }

    // Machines: join every network whose supply area they touch; one wire to the nearest covering pole
    auto addMachine = [&](entt::entity e, bool generator) {
        const glm::vec3 pos = registry.get<TransformComponent>(e).Position;
        const glm::vec3 half = HalfExtentsOf(registry, e);
        Machine m{ e, {}, generator };
        int nearest = -1;
        float nearestDist = 1e30f;
        for (int i = 0; i < P; i++) {
            if (!InSupplyArea(m_Poles[i].position, pos, half)) continue;
            const int n = m_Poles[i].network;
            if (std::find(m.networks.begin(), m.networks.end(), n) == m.networks.end()) {
                m.networks.push_back(n);
                (generator ? m_Networks[n].generators : m_Networks[n].consumers).push_back(e);
            }
            const float d = glm::length(m_Poles[i].position - pos);
            if (d < nearestDist) {
                nearestDist = d;
                nearest = i;
            }
        }
        if (nearest >= 0) {
            const PoleInfo &p = m_Poles[nearest];
            const glm::vec3 top = pos + glm::vec3(0.0f, half.y * 0.8f, 0.0f);
            const glm::vec3 ball = glm::length(p.balls[0] - top) < glm::length(p.balls[1] - top) ? p.balls[0] : p.balls[1];
            m_Wires.push_back({ ball, top, false });
        }
        m_MachineIndex[e] = (int)m_Machines.size();
        m_Machines.push_back(std::move(m));
    };
    auto consumers = registry.view<TransformComponent, PowerConsumerComponent>(entt::exclude<GhostComponent>);
    for (auto e : consumers) addMachine(e, false);
    auto gens = registry.view<TransformComponent, PowerGeneratorComponent>(entt::exclude<GhostComponent>);
    for (auto e : gens) addMachine(e, true);
}

void PowerNetwork::Update(entt::registry &registry, float dt) {
    const size_t fp = Fingerprint(registry);
    if (!m_Built || fp != m_Fingerprint) {
        Rebuild(registry);
        m_Fingerprint = fp;
        m_Built = true;
    }

    for (Network &n : m_Networks) {
        n.demand = false;
        for (entt::entity c : n.consumers)
            if (registry.valid(c) && registry.get<PowerConsumerComponent>(c).wantsPower) {
                n.demand = true;
                break;
            }
        n.powered = false;
        n.burning = 0;
    }

    // Generators burn fuel while any network they feed wants power
    auto gens = registry.view<PowerGeneratorComponent>(entt::exclude<GhostComponent>);
    for (auto e : gens) {
        auto it = m_MachineIndex.find(e);
        if (it == m_MachineIndex.end()) continue;
        const Machine &m = m_Machines[it->second];
        bool demand = false;
        for (int n : m.networks) demand |= m_Networks[n].demand;
        if (!demand) continue;

        auto &gen = gens.get<PowerGeneratorComponent>(e);
        if (gen.fuelRemaining <= 0.0f) {
            if (gen.fuelBuffer <= 0) continue;
            const FuelDef *fuel = FuelDatabase::TryGet(gen.loadedFuelType);
            if (!fuel) continue;
            gen.fuelBuffer--;
            gen.fuelRemaining = fuel->burnTime;
            if (gen.fuelBuffer == 0) gen.loadedFuelType = ItemId::None;
        }
        gen.fuelRemaining -= dt;
        for (int n : m.networks) {
            m_Networks[n].powered = true;
            m_Networks[n].burning++;
        }
    }

    auto consumers = registry.view<PowerConsumerComponent>(entt::exclude<GhostComponent>);
    for (auto e : consumers) {
        auto &c = consumers.get<PowerConsumerComponent>(e);
        c.isPowered = false;
        auto it = m_MachineIndex.find(e);
        if (it == m_MachineIndex.end()) continue;
        for (int n : m_Machines[it->second].networks)
            if (m_Networks[n].powered) c.isPowered = true;
    }
}

PowerNetwork::Status PowerNetwork::GetStatus(entt::entity machine) const {
    auto it = m_MachineIndex.find(machine);
    if (it == m_MachineIndex.end() || m_Machines[it->second].networks.empty()) return Status::NotConnected;
    for (int n : m_Machines[it->second].networks)
        if (m_Networks[n].powered) return Status::Powered;
    return Status::NoPower;
}

int PowerNetwork::GetNetworkOf(entt::entity e) const {
    if (auto p = m_PoleIndex.find(e); p != m_PoleIndex.end()) return m_Poles[p->second].network;
    if (auto m = m_MachineIndex.find(e); m != m_MachineIndex.end() && !m_Machines[m->second].networks.empty())
        return m_Machines[m->second].networks.front();
    return -1;
}

PowerNetwork::NetworkInfo PowerNetwork::GetNetworkInfo(int network) const {
    NetworkInfo info;
    if (network < 0 || network >= (int)m_Networks.size()) return info;
    const Network &n = m_Networks[network];
    info.poles = n.poles;
    info.consumers = (int)n.consumers.size();
    info.generators = (int)n.generators.size();
    info.burningGenerators = n.burning;
    info.powered = n.powered;
    info.demand = n.demand;
    return info;
}

entt::entity PowerNetwork::PoleCovering(glm::vec3 position) const {
    for (const PoleInfo &p : m_Poles)
        if (std::abs(position.x - p.position.x) <= SUPPLY_HALF && std::abs(position.z - p.position.z) <= SUPPLY_HALF) return p.entity;
    return entt::null;
}

void PowerNetwork::PreviewWires(glm::vec3 position, const glm::quat &rotation, std::vector<Wire> &out) const {
    glm::vec3 balls[2];
    BallPositions(position, rotation, balls);
    std::vector<std::pair<float, int>> near;
    for (int j = 0; j < (int)m_Poles.size(); j++) {
        glm::vec3 d = m_Poles[j].position - position;
        d.y = 0.0f;
        const float dist = glm::length(d);
        if (dist <= WIRE_REACH && dist > 0.01f) near.push_back({ dist, j });
    }
    std::sort(near.begin(), near.end());
    for (int k = 0; k < (int)near.size() && k < MAX_WIRES; k++) WirePair(balls, m_Poles[near[k].second].balls, out);
}
