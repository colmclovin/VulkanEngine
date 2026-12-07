#pragma once
#include <unordered_map>
#include <vector>
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

// Electric networks: poles wired to poles, and every machine standing in a pole's supply area.
//
// - Two poles are wired together when they're within WIRE_REACH of each other (each pole takes at most
//   MAX_WIRES of its nearest neighbours, so dense clusters don't turn into a web).
// - A machine is connected when its footprint overlaps a pole's supply square (SUPPLY_HALF either side of
//   the pole, so 9x9 cells), the same rule for generators and consumers.
// - Poles that are wired together form one network. A network is powered while any of its generators is
//   burning fuel; generators only burn while something on their network wants power.
//
// Topology is rebuilt only when poles or machines are added, removed or moved.
class PowerNetwork {
public:
    static constexpr float WIRE_REACH = 12.0f;    // world units between pole centres
    static constexpr float SUPPLY_HALF = 4.5f;    // supply square half-size, world units
    static constexpr int MAX_WIRES = 5;

    // Wire attachment points on the pole model (the two balls on the crossbar), in model space
    static constexpr glm::vec3 BALL_LEFT{ -2.0f, 4.71f, 0.0f };
    static constexpr glm::vec3 BALL_RIGHT{ 2.0f, 4.71f, 0.0f };

    void Update(entt::registry &registry, float dt);
    void Clear() { *this = PowerNetwork{}; }

    enum class Status { NotConnected, NoPower, Powered };
    // Machines with a PowerConsumerComponent or PowerGeneratorComponent
    Status GetStatus(entt::entity machine) const;
    int GetNetworkOf(entt::entity entity) const;   // pole or machine; -1 if none
    struct NetworkInfo {
        int poles = 0, consumers = 0, generators = 0, burningGenerators = 0;
        bool powered = false;
        bool demand = false;
    };
    NetworkInfo GetNetworkInfo(int network) const;
    entt::entity PoleCovering(glm::vec3 position) const;   // a pole whose supply area contains the point

    // --- Rendering
    struct Wire {
        glm::vec3 a, b;
        bool poleToPole;
    };
    const std::vector<Wire> &GetWires() const { return m_Wires; }
    struct PoleInfo {
        entt::entity entity;
        glm::vec3 position;
        glm::vec3 balls[2];
        int network;
    };
    const std::vector<PoleInfo> &GetPoles() const { return m_Poles; }

    static void BallPositions(glm::vec3 position, const glm::quat &rotation, glm::vec3 out[2]);
    // Wires a pole placed at `position` would get (for the placement preview)
    void PreviewWires(glm::vec3 position, const glm::quat &rotation, std::vector<Wire> &out) const;
    static bool InSupplyArea(glm::vec3 pole, glm::vec3 machine, glm::vec3 machineHalfExtents);

private:
    size_t Fingerprint(entt::registry &registry) const;
    void Rebuild(entt::registry &registry);
    static void WirePair(const glm::vec3 a[2], const glm::vec3 b[2], std::vector<Wire> &out);

    struct Machine {
        entt::entity entity;
        std::vector<int> networks;   // every network whose supply area it touches
        bool generator;
    };
    struct Network {
        std::vector<entt::entity> generators, consumers;
        int poles = 0;
        bool powered = false;
        bool demand = false;
        int burning = 0;
    };

    std::vector<PoleInfo> m_Poles;
    std::vector<Machine> m_Machines;
    std::vector<Network> m_Networks;
    std::vector<Wire> m_Wires;
    std::unordered_map<entt::entity, int> m_MachineIndex;   // machine -> index into m_Machines
    std::unordered_map<entt::entity, int> m_PoleIndex;
    size_t m_Fingerprint = 0;
    bool m_Built = false;
};
