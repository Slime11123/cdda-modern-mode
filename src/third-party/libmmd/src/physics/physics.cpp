#include <mmd/physics.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

#if LIBMMD_HAS_BULLET
#include "bullet_compatibility.hpp"
#include <btBulletDynamicsCommon.h>
#include <BulletSoftBody/btSoftBodyHelpers.h>
#include <BulletSoftBody/btSoftBodyRigidBodyCollisionConfiguration.h>
#include <BulletSoftBody/btSoftRigidDynamicsWorld.h>
#endif

namespace mmd {

namespace {
bool finiteVector(const Float3 &value) {
    return std::all_of(value.begin(), value.end(), [](float component) { return std::isfinite(component); });
}
} // namespace

std::vector<SoftMesh> buildSoftMeshes(const PmxModel &model) {
    constexpr std::size_t vertexLimit = 4096;
    std::vector<SoftMesh> result;
    auto available = vertexLimit;
    std::vector<std::size_t> offsets{0};
    for (const auto &material : model.materials)
        offsets.push_back(offsets.back() + material.indexCount);
    std::vector<bool> claimed(model.vertices.size());
    for (std::size_t i = 0; i < model.softBodies.size() && result.size() < 16; ++i) {
        const auto &source = model.softBodies[i];
        if (source.shape > 1 || source.material < 0 || static_cast<std::size_t>(source.material) >= model.materials.size() ||
            !std::isfinite(source.totalMass) || source.totalMass <= 0.0F)
            continue;
        const auto first = offsets[source.material];
        const auto end = offsets[source.material + 1];
        if (first >= end || end > model.indices.size() || end - first > 24576 || (end - first) % 3 != 0)
            continue;
        SoftMesh mesh;
        mesh.softBody = i;
        mesh.vertices.assign(model.indices.begin() + first, model.indices.begin() + end);
        std::ranges::sort(mesh.vertices);
        mesh.vertices.erase(std::unique(mesh.vertices.begin(), mesh.vertices.end()), mesh.vertices.end());
        if (mesh.vertices.size() < 2 || mesh.vertices.size() > available || mesh.vertices.back() >= model.vertices.size() ||
            std::ranges::any_of(mesh.vertices, [&](auto id) { return claimed[id] ||
                !finiteVector(model.vertices[id].position); }))
            continue;
        for (auto index = first; index < end; index += 3) {
            const auto a = model.indices[index];
            const auto b = model.indices[index + 1];
            const auto c = model.indices[index + 2];
            if (source.shape == 0 && (a == b || a == c || b == c))
                continue;
            for (const auto vertex : {a, b, c})
                mesh.triangles.push_back(std::ranges::lower_bound(mesh.vertices, vertex) - mesh.vertices.begin());
        }
        if (mesh.triangles.empty())
            continue;
        available -= mesh.vertices.size();
        for (const auto id : mesh.vertices)
            claimed[id] = true;
        result.push_back(std::move(mesh));
    }
    return result;
}

struct MmdPhysics::Impl {
    PhysicsSettings settings;
    PhysicsStepStats stats;
    std::vector<float> adaptiveRadii;
#if LIBMMD_HAS_BULLET
    void createRigidBodies(const PmxModel &model);
    [[nodiscard]] bool usableJoint(const PmxJoint &joint) const;
    void normalizeRuntimeModes(const PmxModel &model);
    void createConstraints(const PmxModel &model);
    void createSoftBodies(const PmxModel &model);
    struct SoftBody {
        std::unique_ptr<btSoftBody> body;
        std::vector<std::uint32_t> vertices;
        std::vector<bool> pinned;
        bool surface{};
    };

    std::unique_ptr<btDefaultCollisionConfiguration> collisionConfiguration;
    std::unique_ptr<btCollisionDispatcher> dispatcher;
    std::unique_ptr<btDbvtBroadphase> broadphase;
    std::unique_ptr<btSequentialImpulseConstraintSolver> solver;
    std::unique_ptr<btDiscreteDynamicsWorld> world;
    std::vector<std::unique_ptr<btCollisionShape>> shapes;
    std::vector<std::unique_ptr<btDefaultMotionState>> motionStates;
    std::vector<std::unique_ptr<btRigidBody>> bodies;
    std::vector<std::unique_ptr<btTypedConstraint>> constraints;
    std::vector<SoftBody> softBodies;
    std::vector<btTransform> initialTransforms;
    std::vector<btTransform> kinematicStarts;
    std::vector<btTransform> kinematicTargets;
    std::vector<std::uint8_t> kinematicDirty;
    std::vector<std::uint8_t> modes;
    std::vector<std::uint8_t> constraintEndpointsUsable;
    std::unique_ptr<btStaticPlaneShape> floorShape;
    std::unique_ptr<btDefaultMotionState> floorMotionState;
    std::unique_ptr<btRigidBody> floorBody;
    Float3 gravity{0.0F, -98.0F, 0.0F};
    float gravityNoiseAmplitude{};
    float gravityNoiseFrequency{};
    float elapsed{};
    bool floorCollision{};

    ~Impl() {
        if (world == nullptr)
            return;
        for (auto &soft : softBodies)
            static_cast<btSoftRigidDynamicsWorld &>(*world).removeSoftBody(soft.body.get());
        for (auto &constraint : constraints)
            world->removeConstraint(constraint.get());
        if (floorBody != nullptr)
            world->removeRigidBody(floorBody.get());
        for (auto &body : bodies)
            world->removeRigidBody(body.get());
    }
#endif
};

#if LIBMMD_HAS_BULLET
namespace {

btVector3 vector(const Float3 &value) {
    return {value[0], value[1], value[2]};
}
Float3 vector(const btVector3 &value) {
    return {value.x(), value.y(), value.z()};
}

bool finite(const Float3 &value) {
    return std::ranges::all_of(value, [](float component) { return std::isfinite(component); });
}

btQuaternion rotation(const Float3 &euler) {
    btQuaternion value;
    value.setEulerZYX(euler[2], euler[1], euler[0]);
    return value;
}

btTransform transform(const Float3 &position, const Float3 &euler) {
    return btTransform(rotation(euler), vector(position));
}

btTransform transform(const PhysicsTransform &value) {
    return btTransform(btQuaternion(value.rotation[0], value.rotation[1], value.rotation[2], value.rotation[3]),
                       vector(value.position));
}

btTransform interpolate(const btTransform &from, const btTransform &to, btScalar amount) {
    const auto rotation = from.getRotation().slerp(to.getRotation(), amount);
    const auto position = from.getOrigin() * (1.0F - amount) + to.getOrigin() * amount;
    return btTransform(rotation, position);
}

bool finite(const PhysicsTransform &value) {
    return std::ranges::all_of(value.position, [](float component) { return std::isfinite(component); }) &&
           std::ranges::all_of(value.rotation, [](float component) { return std::isfinite(component); });
}

PhysicsTransform transform(const btTransform &value) {
    const auto &q = value.getRotation();
    return {vector(value.getOrigin()), {q.x(), q.y(), q.z(), q.w()}};
}

} // namespace
#endif

#if LIBMMD_HAS_BULLET
void MmdPhysics::Impl::createRigidBodies(const PmxModel &model) {
    shapes.reserve(model.rigidBodies.size());
    motionStates.reserve(model.rigidBodies.size());
    bodies.reserve(model.rigidBodies.size());
    initialTransforms.reserve(model.rigidBodies.size());
    kinematicStarts.reserve(model.rigidBodies.size());
    kinematicTargets.reserve(model.rigidBodies.size());
    kinematicDirty.reserve(model.rigidBodies.size());
    modes.reserve(model.rigidBodies.size());
    constraintEndpointsUsable.reserve(model.rigidBodies.size());
    for (const auto &source : model.rigidBodies) {
        const auto validDimension = [](float value) {
            return std::isfinite(value) && std::abs(value) >= 0.001F && std::abs(value) <= 128.0F;
        };
        bool invalidShape = !source.physicsEnabled;
        if (!invalidShape) {
            switch (source.shape) {
            case 0:
                invalidShape = !validDimension(source.size[0]);
                if (!invalidShape)
                    shapes.push_back(std::make_unique<btSphereShape>(std::abs(source.size[0])));
                break;
            case 1:
                invalidShape = !validDimension(source.size[0]) || !validDimension(source.size[1]) ||
                               !validDimension(source.size[2]);
                if (!invalidShape) {
                    const Float3 boxSize{std::abs(source.size[0]), std::abs(source.size[1]), std::abs(source.size[2])};
                    shapes.push_back(std::make_unique<btBoxShape>(vector(boxSize)));
                }
                break;
            case 2:
                invalidShape = !validDimension(source.size[0]) || !validDimension(source.size[1]);
                if (!invalidShape)
                    shapes.push_back(
                        std::make_unique<btCapsuleShape>(std::abs(source.size[0]), std::abs(source.size[1])));
                break;
            default:
                invalidShape = true;
                break;
            }
        }
        if (invalidShape)
            shapes.push_back(std::make_unique<btEmptyShape>());
        // Upstream MikuMikuDayo sets an explicit 0.01 margin on every rigid
        // shape instead of relying on the Bullet default.
        shapes.back()->setMargin(0.01F);
        const bool invalidTransform = !finite(source.position) || !finite(source.rotation);
        const auto initial =
            invalidTransform ? btTransform::getIdentity() : transform(source.position, source.rotation);
        initialTransforms.push_back(initial);
        kinematicStarts.push_back(initial);
        kinematicTargets.push_back(initial);
        kinematicDirty.push_back(0);
        motionStates.push_back(std::make_unique<btDefaultMotionState>(initial));
        // Some otherwise valid MMD models contain decorative rigid bodies with
        // invalid collision geometry. Bullet's btEmptyShape cannot compute
        // dynamic inertia, so keep those bodies as static placeholders. This
        // preserves the PMX body index mapping while avoiding an assertion in
        // btEmptyShape::calculateLocalInertia().
        const bool invalidMass = !std::isfinite(source.mass) || source.mass <= 0.0F;
        const btScalar candidateMass = (source.mode == 0 || invalidShape || invalidMass) ? 0.0F :
                                       std::clamp(source.mass, 0.0001F, 1000.0F);
        btVector3 inertia;
        inertia.setZero();
        if (candidateMass > 0.0F)
            shapes.back()->calculateLocalInertia(candidateMass, inertia);
        const bool unusableDynamicBody =
            candidateMass > 0.0F && (!std::isfinite(inertia.x()) || !std::isfinite(inertia.y()) ||
                                     !std::isfinite(inertia.z()) || inertia.length2() <= SIMD_EPSILON * SIMD_EPSILON);
        const bool dynamicUsable = candidateMass > 0.0F && !unusableDynamicBody && !invalidTransform;
        const bool constraintEndpointUsable = source.physicsEnabled && !invalidShape && !invalidTransform &&
                                              (source.mode == 0 || (dynamicUsable && !invalidMass));
        const btScalar effectiveMass = dynamicUsable ? candidateMass : 0.0F;
        const auto effectiveMode = dynamicUsable ? source.mode : std::uint8_t{0};
        if (!dynamicUsable)
            inertia.setZero();
        btRigidBody::btRigidBodyConstructionInfo info(effectiveMass, motionStates.back().get(), shapes.back().get(),
                                                      inertia);
        info.m_linearDamping = source.linearDamping;
        info.m_angularDamping = source.angularDamping;
        info.m_additionalDamping = true;
        info.m_restitution = std::clamp(source.restitution, 0.0F, 1.0F);
        info.m_friction = std::clamp(source.friction, 0.0F, 4.0F);
        bodies.push_back(std::make_unique<btRigidBody>(info));
        modes.push_back(effectiveMode);
        constraintEndpointsUsable.push_back(constraintEndpointUsable ? 1U : 0U);
        bodies.back()->setSleepingThresholds(0.01F, 0.1F * std::numbers::pi_v<float> / 180.0F);
        bodies.back()->setActivationState(DISABLE_DEACTIVATION);
        bodies.back()->setUserIndex(static_cast<int>(bodies.size() - 1));
        if (effectiveMode == 0) {
            bodies.back()->setCollisionFlags(bodies.back()->getCollisionFlags() |
                                             btCollisionObject::CF_KINEMATIC_OBJECT);
        }
        const short group = static_cast<short>(1U << std::min<std::uint8_t>(source.group, 15));
        // Pass the PMX mask to Bullet unchanged, matching upstream
        // MikuMikuDayo (groupMask = r.passGroup). Real models are authored
        // for this convention: e.g. Tda-style legs use group 0 / mask
        // 0xffff (collide with everything) while skirt panels use groups
        // 14-15 / mask 0x3fff (collide with the body, not each other).
        // Inverting the mask here used to leave legs colliding with nothing
        // while enabling skirt self-collision instead.
        const short mask = static_cast<short>(source.collisionMask);
        world->addRigidBody(bodies.back().get(), group, mask);
    }
}

bool MmdPhysics::Impl::usableJoint(const PmxJoint &source) const {
    if (!source.physicsEnabled || source.type > 5 || source.bodyA < 0 || source.bodyB < 0 ||
        source.bodyA == source.bodyB || static_cast<std::size_t>(source.bodyA) >= bodies.size() ||
        static_cast<std::size_t>(source.bodyB) >= bodies.size())
        return false;
    const auto a = static_cast<std::size_t>(source.bodyA);
    const auto b = static_cast<std::size_t>(source.bodyB);
    if (constraintEndpointsUsable[a] == 0 || constraintEndpointsUsable[b] == 0 ||
        (bodies[a]->getInvMass() <= 0.0F && bodies[b]->getInvMass() <= 0.0F))
        return false;
    return finite(source.position) && finite(source.rotation) && finite(source.translationMinimum) &&
           finite(source.translationMaximum) && finite(source.rotationMinimum) && finite(source.rotationMaximum) &&
           finite(source.translationSpring) && finite(source.rotationSpring);
}

void MmdPhysics::Impl::normalizeRuntimeModes(const PmxModel &model) {
    // Only a usable joint connecting directly related bones establishes a
    // physics chain. Unrelated auxiliary bodies on the parent bone must not
    // change a child's mode 2 animated translation semantics.
    const auto normalize = [&](std::size_t parentBody, std::size_t childBody) {
        const auto parentBone = model.rigidBodies[parentBody].bone;
        const auto childBone = model.rigidBodies[childBody].bone;
        if ((modes[parentBody] == 1 || modes[parentBody] == 2) && modes[childBody] == 2 && parentBone >= 0 &&
            childBone >= 0 && parentBone != childBone && static_cast<std::size_t>(parentBone) < model.bones.size() &&
            static_cast<std::size_t>(childBone) < model.bones.size() &&
            model.bones[static_cast<std::size_t>(childBone)].parent == parentBone)
            modes[childBody] = 1;
    };
    for (const auto &joint : model.joints) {
        if (!usableJoint(joint))
            continue;
        const auto a = static_cast<std::size_t>(joint.bodyA);
        const auto b = static_cast<std::size_t>(joint.bodyB);
        normalize(a, b);
        normalize(b, a);
    }
}

void MmdPhysics::Impl::createConstraints(const PmxModel &model) {
    const auto &profile = settings.compatibility;
    constraints.reserve(model.joints.size());
    for (const auto &source : model.joints) {
        if (!usableJoint(source))
            continue;
        const auto bodyAIndex = static_cast<std::size_t>(source.bodyA);
        const auto bodyBIndex = static_cast<std::size_t>(source.bodyB);
        const auto &bodyA = bodies[bodyAIndex];
        const auto &bodyB = bodies[bodyBIndex];
        const auto jointWorld = transform(source.position, source.rotation);
        const auto frameA = initialTransforms[bodyAIndex].inverse() * jointWorld;
        const auto frameB = initialTransforms[bodyBIndex].inverse() * jointWorld;
        std::unique_ptr<btTypedConstraint> extended;
        switch (source.type) {
        case 1: {
            auto joint = std::make_unique<btGeneric6DofConstraint>(*bodyA, *bodyB, frameA, frameB, true);
            joint->setLinearLowerLimit(vector(source.translationMinimum));
            joint->setLinearUpperLimit(vector(source.translationMaximum));
            joint->setAngularLowerLimit(vector(source.rotationMinimum));
            joint->setAngularUpperLimit(vector(source.rotationMaximum));
            extended = std::move(joint);
            break;
        }
        case 2:
            extended = std::make_unique<btPoint2PointConstraint>(*bodyA, *bodyB, frameA.getOrigin(), frameB.getOrigin());
            break;
        case 3: {
            auto joint = std::make_unique<btConeTwistConstraint>(*bodyA, *bodyB, frameA, frameB);
            const auto span = [&](int axis) {
                return std::min(std::numbers::pi_v<float>,
                                std::max(std::abs(source.rotationMinimum[axis]),
                                         std::abs(source.rotationMaximum[axis])));
            };
            joint->setLimit(span(2), span(1), span(0));
            extended = std::move(joint);
            break;
        }
        case 4: {
            auto joint = std::make_unique<btSliderConstraint>(*bodyA, *bodyB, frameA, frameB, true);
            joint->setLowerLinLimit(source.translationMinimum[0]);
            joint->setUpperLinLimit(source.translationMaximum[0]);
            joint->setLowerAngLimit(source.rotationMinimum[0]);
            joint->setUpperAngLimit(source.rotationMaximum[0]);
            extended = std::move(joint);
            break;
        }
        case 5: {
            auto joint = std::make_unique<btHingeConstraint>(*bodyA, *bodyB, frameA, frameB);
            joint->setLimit(source.rotationMinimum[2], source.rotationMaximum[2]);
            extended = std::move(joint);
            break;
        }
        default:
            break;
        }
        if (extended) {
            world->addConstraint(extended.get());
            constraints.push_back(std::move(extended));
            continue;
        }
        std::unique_ptr<btGeneric6DofSpringConstraint> joint;
        if (profile.useBullet275Constraint)
            joint = std::make_unique<internal::Bullet275SpringConstraint>(*bodyA, *bodyB, frameA, frameB, true);
        else
            joint = std::make_unique<btGeneric6DofSpringConstraint>(*bodyA, *bodyB, frameA, frameB, true);
        joint->setUseFrameOffset(profile.useFrameOffset);
        for (int axis = 0; axis < 6; ++axis)
            joint->setParam(BT_CONSTRAINT_STOP_ERP, profile.stopErp, axis);
        joint->setLinearLowerLimit(vector(source.translationMinimum));
        joint->setLinearUpperLimit(vector(source.translationMaximum));
        joint->setAngularLowerLimit(vector(source.rotationMinimum));
        joint->setAngularUpperLimit(vector(source.rotationMaximum));
        for (int axis = 0; axis < 3; ++axis) {
            if (source.translationSpring[static_cast<std::size_t>(axis)] > 0.0F) {
                joint->enableSpring(axis, true);
                joint->setStiffness(axis, std::min(source.translationSpring[static_cast<std::size_t>(axis)], 1000.0F));
            }
            if (source.rotationSpring[static_cast<std::size_t>(axis)] > 0.0F) {
                joint->enableSpring(axis + 3, true);
                joint->setStiffness(axis + 3, std::min(source.rotationSpring[static_cast<std::size_t>(axis)], 1000.0F));
            }
        }
        joint->setEquilibriumPoint();
        // Upstream adds the constraint without disabling collision between
        // the linked bodies, so joint-connected pairs (e.g. hip to top
        // skirt row) still collide subject to their masks.
        world->addConstraint(joint.get());
        constraints.push_back(std::move(joint));
    }
}

void MmdPhysics::Impl::createSoftBodies(const PmxModel &model) {
    auto &softWorld = static_cast<btSoftRigidDynamicsWorld &>(*world);
    for (auto &mesh : buildSoftMeshes(model)) {
        const auto &source = model.softBodies[mesh.softBody];
        auto &description = softBodies.emplace_back();
        description.vertices = std::move(mesh.vertices);
        description.pinned.resize(description.vertices.size());
        description.surface = source.shape == 0;
        std::vector<btVector3> points;
        points.reserve(description.vertices.size());
        for (const auto id : description.vertices)
            points.push_back(vector(model.vertices[id].position));
        std::vector<btScalar> masses(points.size(), 1.0F);
        description.body = std::make_unique<btSoftBody>(&softWorld.getWorldInfo(), static_cast<int>(points.size()),
                                                        points.data(), masses.data());
        auto &soft = *description.body;
        std::set<std::pair<int, int>> edges;
        for (std::size_t i = 0; i < mesh.triangles.size(); i += 3) {
            const int a = mesh.triangles[i];
            const int b = mesh.triangles[i + 1];
            const int c = mesh.triangles[i + 2];
            for (const auto [from, to] : {std::pair{a, b}, std::pair{b, c}, std::pair{c, a}}) {
                if (from != to && (points[from] - points[to]).length2() > 1e-8F &&
                    edges.emplace(std::min(from, to), std::max(from, to)).second)
                    soft.appendLink(from, to);
            }
            if (description.surface && (points[b] - points[a]).cross(points[c] - points[a]).length2() > 1e-12F)
                soft.appendFace(a, b, c);
        }
        const auto bounded = [](float value, float minimum = 0.0F, float maximum = 1.0F) {
            return std::isfinite(value) ? std::clamp(value, minimum, maximum) : minimum;
        };
        soft.getCollisionShape()->setMargin(bounded(source.collisionMargin, 0.005F, 0.5F));
        soft.setTotalMass(std::clamp(source.totalMass, 0.001F, 100.0F));
        soft.m_cfg.aeromodel = static_cast<btSoftBody::eAeroModel::_>(std::clamp(source.aeroModel, 0,
                                                      static_cast<int>(btSoftBody::eAeroModel::F_OneSided)));
        soft.m_cfg.kVCF = bounded(source.config[0]);
        soft.m_cfg.kDP = bounded(source.config[1]);
        soft.m_cfg.kDG = bounded(source.config[2]);
        soft.m_cfg.kLF = bounded(source.config[3]);
        soft.m_cfg.kPR = bounded(source.config[4], -2.0F, 2.0F);
        soft.m_cfg.kVC = bounded(source.config[5]);
        soft.m_cfg.kDF = bounded(source.config[6]);
        soft.m_cfg.kMT = bounded(source.config[7]);
        soft.m_cfg.kCHR = bounded(source.config[8]);
        soft.m_cfg.kKHR = bounded(source.config[9]);
        soft.m_cfg.kSHR = bounded(source.config[10]);
        soft.m_cfg.kAHR = bounded(source.config[11]);
        soft.m_cfg.viterations = std::clamp(source.iteration[0], 0, settings.solverIterations);
        soft.m_cfg.piterations = std::clamp(source.iteration[1], 1, settings.solverIterations);
        soft.m_cfg.diterations = std::clamp(source.iteration[2], 0, settings.solverIterations);
        soft.m_cfg.citerations = std::clamp(source.iteration[3], 0, settings.solverIterations);
        soft.m_materials[0]->m_kLST = bounded(source.materialConfig[0]);
        soft.m_materials[0]->m_kAST = bounded(source.materialConfig[1]);
        soft.m_materials[0]->m_kVST = bounded(source.materialConfig[2]);
        soft.m_cfg.collisions = btSoftBody::fCollision::SDF_RS;
        if (source.flags & 1U)
            soft.generateBendingConstraints(std::clamp(source.bendingLinkDistance, 2, 3));
        if (description.surface && (source.flags & 2U) && soft.m_faces.size() > 0) {
            soft.m_cfg.kSRHR_CL = bounded(source.cluster[0]);
            soft.m_cfg.kSKHR_CL = bounded(source.cluster[1]);
            soft.m_cfg.kSSHR_CL = bounded(source.cluster[2]);
            soft.m_cfg.kSR_SPLT_CL = bounded(source.cluster[3]);
            soft.m_cfg.kSK_SPLT_CL = bounded(source.cluster[4]);
            soft.m_cfg.kSS_SPLT_CL = bounded(source.cluster[5]);
            soft.generateClusters(std::clamp(source.clusterCount, 1, 16), settings.solverIterations);
            soft.m_cfg.collisions = btSoftBody::fCollision::CL_RS | btSoftBody::fCollision::CL_SS;
        }
        const auto nodeIndex = [&](std::uint32_t vertex) {
            const auto found = std::ranges::lower_bound(description.vertices, vertex);
            return found != description.vertices.end() && *found == vertex ?
                   static_cast<int>(found - description.vertices.begin()) : -1;
        };
        for (const auto vertex : source.pinnedVertices) {
            const auto node = nodeIndex(vertex);
            if (node >= 0) {
                soft.setMass(node, 0.0F);
                description.pinned[node] = true;
            }
        }
        std::vector<bool> anchored(description.vertices.size());
        for (const auto &anchor : source.anchors) {
            const auto node = nodeIndex(anchor.vertex);
            if (node >= 0 && !description.pinned[node] && !anchored[node] && anchor.rigidBody >= 0 &&
                static_cast<std::size_t>(anchor.rigidBody) < bodies.size() && constraintEndpointsUsable[anchor.rigidBody]) {
                soft.appendAnchor(node, bodies[anchor.rigidBody].get(), anchor.nearMode);
                anchored[node] = true;
            }
        }
        const auto group = static_cast<short>(1U << std::min<std::uint8_t>(source.group, 15));
        softWorld.addSoftBody(&soft, group, static_cast<short>(source.collisionMask));
    }
}
#endif

MmdPhysics::MmdPhysics(const PmxModel &model) : MmdPhysics(model, PhysicsSettings{}) {}

MmdPhysics::MmdPhysics(const PmxModel &model, const PhysicsSettings &settings) : impl_(std::make_unique<Impl>()) {
    const auto &profile = settings.compatibility;
    if (settings.solverIterations < 1 || settings.solverIterations > 1000 || !std::isfinite(settings.fixedTimeStep) ||
        settings.fixedTimeStep < 1.0F / 10000.0F || settings.fixedTimeStep > 0.25F ||
        !std::isfinite(profile.constraintForceMixing) || profile.constraintForceMixing < 0.0F ||
        !std::isfinite(profile.stopErp) || profile.stopErp < 0.0F || profile.stopErp > 1.0F ||
        (profile.useBullet275Constraint && profile.useFrameOffset) || settings.maxAdaptiveSubsteps < 1 ||
        settings.maxAdaptiveSubsteps > 4096 || !std::isfinite(settings.maxRotationPerStep) ||
        settings.maxRotationPerStep <= 0 || !std::isfinite(settings.translationRadiusFraction) ||
        settings.translationRadiusFraction <= 0)
        throw std::invalid_argument("Invalid MMD physics settings");
    impl_->settings = settings;
    impl_->adaptiveRadii.resize(model.rigidBodies.size());
    for (const auto index : settings.adaptiveKinematicBodies) {
        if (index >= model.rigidBodies.size())
            throw std::invalid_argument("Adaptive kinematic body index is out of range");
        const auto &body = model.rigidBodies[index];
        if (!body.physicsEnabled || body.mode != 0 || body.shape != 2 || !std::isfinite(body.size[0]) ||
            std::abs(body.size[0]) < 0.001F)
            throw std::invalid_argument("Adaptive kinematic body must be an enabled mode 0 capsule");
        impl_->adaptiveRadii[index] = std::abs(body.size[0]);
    }
    const auto finiteValues = [](const auto &values) {
        return std::ranges::all_of(values, [](const float value) { return std::isfinite(value); });
    };
    for (const auto &source : model.rigidBodies) {
        if (!finiteValues(source.size) || !finiteValues(source.position) || !finiteValues(source.rotation) ||
            !std::isfinite(source.mass) || !std::isfinite(source.linearDamping) ||
            !std::isfinite(source.angularDamping) || !std::isfinite(source.restitution) ||
            !std::isfinite(source.friction))
            throw std::runtime_error("PMX rigid body contains a non-finite numeric value");
    }
#if LIBMMD_HAS_BULLET
    if (model.softBodies.empty())
        impl_->collisionConfiguration = std::make_unique<btDefaultCollisionConfiguration>();
    else
        impl_->collisionConfiguration = std::make_unique<btSoftBodyRigidBodyCollisionConfiguration>();
    impl_->dispatcher = std::make_unique<btCollisionDispatcher>(impl_->collisionConfiguration.get());
    impl_->broadphase = std::make_unique<btDbvtBroadphase>();
    impl_->solver = std::make_unique<btSequentialImpulseConstraintSolver>();
    if (model.softBodies.empty()) {
        impl_->world = std::make_unique<btDiscreteDynamicsWorld>(impl_->dispatcher.get(), impl_->broadphase.get(),
                                                                impl_->solver.get(), impl_->collisionConfiguration.get());
    } else {
        impl_->world = std::make_unique<btSoftRigidDynamicsWorld>(impl_->dispatcher.get(), impl_->broadphase.get(),
                                                                 impl_->solver.get(), impl_->collisionConfiguration.get());
    }
    impl_->world->setGravity(vector(impl_->gravity));
    impl_->world->getSolverInfo().m_numIterations = settings.solverIterations;
    impl_->world->getSolverInfo().m_globalCfm = profile.constraintForceMixing;
    impl_->createRigidBodies(model);
    impl_->normalizeRuntimeModes(model);
    impl_->createConstraints(model);
    if (!model.softBodies.empty())
        impl_->createSoftBodies(model);
#else
    static_cast<void>(model);
#endif
}

MmdPhysics::~MmdPhysics() = default;
MmdPhysics::MmdPhysics(MmdPhysics &&) noexcept = default;
MmdPhysics &MmdPhysics::operator=(MmdPhysics &&) noexcept = default;

SoftBodySimulation::SoftBodySimulation(const PmxModel &model)
    : initial_(model.vertices.size()), positions_(model.vertices.size()), velocities_(model.vertices.size()),
      pinned_(model.vertices.size()) {
    for (std::size_t index = 0; index < model.vertices.size(); ++index) {
        initial_[index] = model.vertices[index].position;
        positions_[index] = initial_[index];
    }
    for (const auto &softBody : model.softBodies) {
        if (softBody.material < 0 || static_cast<std::size_t>(softBody.material) >= model.materials.size())
            continue;
        std::size_t firstIndex = 0;
        for (std::size_t material = 0; material < static_cast<std::size_t>(softBody.material); ++material) {
            firstIndex += model.materials[material].indexCount;
        }
        if (firstIndex >= model.indices.size())
            continue;
        const auto materialIndexCount = model.materials[static_cast<std::size_t>(softBody.material)].indexCount;
        const auto lastIndex =
            firstIndex + std::min<std::size_t>(materialIndexCount, model.indices.size() - firstIndex);
        for (std::size_t index = firstIndex; index < lastIndex; ++index) {
            const auto vertex = model.indices[index];
            if (vertex < model.vertices.size())
                activeVertices_.push_back(vertex);
        }
        ++bodyCount_;
        for (const auto vertex : softBody.pinnedVertices) {
            if (vertex >= 0 && static_cast<std::size_t>(vertex) < pinned_.size())
                pinned_[static_cast<std::size_t>(vertex)] = 1;
        }
    }
    std::ranges::sort(activeVertices_);
    activeVertices_.erase(std::unique(activeVertices_.begin(), activeVertices_.end()), activeVertices_.end());
}

void SoftBodySimulation::reset() {
    positions_ = initial_;
    std::fill(velocities_.begin(), velocities_.end(), Float3{});
}

void SoftBodySimulation::step(float deltaSeconds, const Float3 &gravity) {
    if (!available() || !std::isfinite(deltaSeconds) || !finiteVector(gravity) || !(deltaSeconds > 0.0F))
        return;
    const float dt = std::min(deltaSeconds, 0.05F);
    const float damping = std::pow(0.995F, dt * 60.0F);
    for (const auto vertex : activeVertices_) {
        const auto index = static_cast<std::size_t>(vertex);
        if (pinned_[index] != 0) {
            positions_[index] = initial_[index];
            velocities_[index] = {};
            continue;
        }
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const auto displacement = positions_[index][axis] - initial_[index][axis];
            velocities_[index][axis] += (gravity[axis] - displacement * 4.0F) * dt;
            velocities_[index][axis] *= damping;
            positions_[index][axis] += velocities_[index][axis] * dt;
        }
    }
}

void SoftBodySimulation::apply(std::span<PmxVertex> vertices) const {
    const auto count = std::min(vertices.size(), positions_.size());
    for (const auto vertex : activeVertices_) {
        const auto index = static_cast<std::size_t>(vertex);
        if (index >= count)
            continue;
        // The input vertices already contain VMD skinning and morph results.
        // Apply only the simulated displacement instead of restoring bind
        // positions over the animated mesh.
        for (std::size_t axis = 0; axis < 3; ++axis) {
            vertices[index].position[axis] += positions_[index][axis] - initial_[index][axis];
        }
    }
}

bool MmdPhysics::available() const noexcept {
#if LIBMMD_HAS_BULLET
    return impl_ != nullptr && impl_->world != nullptr;
#else
    return false;
#endif
}

std::size_t MmdPhysics::bodyCount() const noexcept {
#if LIBMMD_HAS_BULLET
    return impl_->bodies.size();
#else
    return 0;
#endif
}

std::size_t MmdPhysics::jointCount() const noexcept {
#if LIBMMD_HAS_BULLET
    return impl_->constraints.size();
#else
    return 0;
#endif
}

std::uint8_t MmdPhysics::bodyMode(std::size_t body) const noexcept {
#if LIBMMD_HAS_BULLET
    return impl_ != nullptr && body < impl_->modes.size() ? impl_->modes[body] : std::uint8_t{0};
#else
    static_cast<void>(body);
    return 0;
#endif
}

void MmdPhysics::reset() {
    impl_->stats.substeps = 0;
    impl_->stats.motionBudgetExceeded = false;
    impl_->stats.unstable = false;
    impl_->stats.contacts.clear();
#if LIBMMD_HAS_BULLET
    for (std::size_t i = 0; i < impl_->bodies.size(); ++i) {
        impl_->bodies[i]->setWorldTransform(impl_->initialTransforms[i]);
        impl_->bodies[i]->getMotionState()->setWorldTransform(impl_->initialTransforms[i]);
        impl_->bodies[i]->setInterpolationWorldTransform(impl_->initialTransforms[i]);
        impl_->bodies[i]->setLinearVelocity({0, 0, 0});
        impl_->bodies[i]->setAngularVelocity({0, 0, 0});
        impl_->bodies[i]->setInterpolationLinearVelocity({0, 0, 0});
        impl_->bodies[i]->setInterpolationAngularVelocity({0, 0, 0});
        impl_->bodies[i]->clearForces();
        impl_->bodies[i]->activate(true);
        impl_->kinematicStarts[i] = impl_->initialTransforms[i];
        impl_->kinematicTargets[i] = impl_->initialTransforms[i];
        impl_->kinematicDirty[i] = 0;
    }
    impl_->world->getBroadphase()->resetPool(impl_->dispatcher.get());
    impl_->world->getConstraintSolver()->reset();
    impl_->elapsed = 0.0F;
    impl_->world->setGravity(vector(impl_->gravity));
#endif
}

void MmdPhysics::step(float deltaSeconds) {
    impl_->stats.substeps = 0;
    impl_->stats.motionBudgetExceeded = false;
    impl_->stats.unstable = false;
    impl_->stats.contacts.clear();
#if LIBMMD_HAS_BULLET
    if (std::isfinite(deltaSeconds) && deltaSeconds > 0.0F) {
        const float dt = std::min(deltaSeconds, 0.25F);
        impl_->elapsed += dt;
        auto gravity = impl_->gravity;
        if (impl_->gravityNoiseAmplitude > 0.0F && impl_->gravityNoiseFrequency > 0.0F) {
            gravity[1] += impl_->gravityNoiseAmplitude *
                          std::sin(impl_->elapsed * impl_->gravityNoiseFrequency * 2.0F * std::numbers::pi_v<float>);
        }
        impl_->world->setGravity(vector(gravity));
        if (!impl_->softBodies.empty())
            static_cast<btSoftRigidDynamicsWorld &>(*impl_->world).getWorldInfo().m_gravity = vector(gravity);
        const float fixedStep = impl_->settings.fixedTimeStep;
        const auto timeSteps = std::max(1, static_cast<int>(std::ceil(dt / fixedStep)));
        // Clamp before converting to int, including unusually large finite PMX motion.
        double requestedMotionSteps = 1;
        for (std::size_t body = 0; body < impl_->bodies.size(); ++body) {
            const auto radius = impl_->adaptiveRadii[body];
            if (radius <= 0 || impl_->modes[body] != 0 || impl_->kinematicDirty[body] == 0)
                continue;
            const auto &from = impl_->kinematicStarts[body];
            const auto &to = impl_->kinematicTargets[body];
            const auto angle = from.getRotation().angleShortestPath(to.getRotation());
            const auto distance = (to.getOrigin() - from.getOrigin()).length();
            requestedMotionSteps = std::max(
                {requestedMotionSteps, std::ceil(static_cast<double>(angle) / impl_->settings.maxRotationPerStep),
                 std::ceil(static_cast<double>(distance) /
                           std::max(0.001F, radius * impl_->settings.translationRadiusFraction))});
        }
        impl_->stats.motionBudgetExceeded = requestedMotionSteps > impl_->settings.maxAdaptiveSubsteps;
        const auto motionSteps =
            static_cast<int>(std::min(requestedMotionSteps, static_cast<double>(impl_->settings.maxAdaptiveSubsteps)));
        // The adaptive cap must never weaken the existing fixed-time budget.
        const auto substeps = std::max(timeSteps, motionSteps);
        impl_->stats.substeps = substeps;
        const auto substep = dt / static_cast<float>(substeps);
        for (int step = 0; step < substeps; ++step) {
            const auto amount = static_cast<btScalar>(step + 1) / static_cast<btScalar>(substeps);
            for (std::size_t body = 0; body < impl_->bodies.size(); ++body) {
                if (impl_->modes[body] != 0 || impl_->kinematicDirty[body] == 0)
                    continue;
                const auto world = interpolate(impl_->kinematicStarts[body], impl_->kinematicTargets[body], amount);
                impl_->bodies[body]->setWorldTransform(world);
                impl_->bodies[body]->getMotionState()->setWorldTransform(world);
                // saveKinematicState derives contact velocity from the PREVIOUS
                // interpolation transform. Only reset/teleport may overwrite it.
                impl_->world->updateSingleAabb(impl_->bodies[body].get());
            }
            impl_->world->stepSimulation(substep, 0, substep);
            for (const auto &body : impl_->bodies) {
                const auto &origin = body->getWorldTransform().getOrigin();
                if (!finiteVector(vector(origin)) || origin.length2() > 65536.0F) {
                    impl_->stats.unstable = true;
                    return;
                }
            }
            for (const auto &entry : impl_->softBodies) {
                for (int node = 0; node < entry.body->m_nodes.size(); ++node) {
                    const auto &position = entry.body->m_nodes[node].m_x;
                    if (!finiteVector(vector(position)) || position.length2() > 65536.0F) {
                        impl_->stats.unstable = true;
                        return;
                    }
                }
            }
            if (!impl_->settings.collectContactDiagnostics)
                continue;
            for (int manifoldIndex = 0; manifoldIndex < impl_->dispatcher->getNumManifolds(); ++manifoldIndex) {
                const auto *manifold = impl_->dispatcher->getManifoldByIndexInternal(manifoldIndex);
                for (int point = 0; point < manifold->getNumContacts(); ++point) {
                    const auto distance = manifold->getContactPoint(point).getDistance();
                    if (distance <= 0)
                        impl_->stats.contacts.push_back({manifold->getBody0()->getUserIndex(),
                                                         manifold->getBody1()->getUserIndex(),
                                                         static_cast<float>(-distance)});
                }
            }
        }
        for (std::size_t body = 0; body < impl_->bodies.size(); ++body) {
            if (impl_->kinematicDirty[body] == 0)
                continue;
            impl_->bodies[body]->setWorldTransform(impl_->kinematicTargets[body]);
            impl_->bodies[body]->getMotionState()->setWorldTransform(impl_->kinematicTargets[body]);
            impl_->bodies[body]->setInterpolationWorldTransform(impl_->kinematicTargets[body]);
            impl_->kinematicStarts[body] = impl_->kinematicTargets[body];
            impl_->kinematicDirty[body] = 0;
        }
    }
#else
    static_cast<void>(deltaSeconds);
#endif
}

void MmdPhysics::positionSoftNodes(bool reset, const std::function<Float3(std::uint32_t)> &animatedPosition) {
#if LIBMMD_HAS_BULLET
    for (auto &entry : impl_->softBodies) {
        for (std::size_t i = 0; i < entry.vertices.size(); ++i) {
            if (!reset && !entry.pinned[i])
                continue;
            const auto position = animatedPosition(entry.vertices[i]);
            if (!finiteVector(position))
                continue;
            auto &node = entry.body->m_nodes[static_cast<int>(i)];
            node.m_x = vector(position);
            node.m_q = node.m_x;
            node.m_v.setZero();
            node.m_vn.setZero();
            node.m_f.setZero();
        }
        if (reset) {
            entry.body->updateBounds();
            entry.body->updateNormals();
        }
    }
#else
    static_cast<void>(reset);
    static_cast<void>(animatedPosition);
#endif
}

void MmdPhysics::readSoftVertices(std::vector<SoftVertex> &vertices) const {
    vertices.clear();
#if LIBMMD_HAS_BULLET
    if (impl_->stats.unstable)
        return;
    for (const auto &entry : impl_->softBodies) {
        for (std::size_t i = 0; i < entry.vertices.size(); ++i) {
            if (entry.pinned[i])
                continue;
            const auto &node = entry.body->m_nodes[static_cast<int>(i)];
            if (finiteVector(vector(node.m_x))) {
                const auto normal = entry.surface && finiteVector(vector(node.m_n)) ? vector(node.m_n) : Float3{};
                vertices.push_back({entry.vertices[i], vector(node.m_x), normal});
            }
        }
    }
#endif
}

std::size_t MmdPhysics::softBodyCount() const noexcept {
#if LIBMMD_HAS_BULLET
    return impl_->softBodies.size();
#else
    return 0;
#endif
}

void MmdPhysics::setGravity(const Float3 &gravity) {
    if (!finiteVector(gravity))
        return;
#if LIBMMD_HAS_BULLET
    impl_->gravity = gravity;
    impl_->world->setGravity(vector(gravity));
#else
    static_cast<void>(gravity);
#endif
}

void MmdPhysics::setGravityNoise(float amplitude, float frequency) {
    if (!std::isfinite(amplitude) || !std::isfinite(frequency))
        return;
#if LIBMMD_HAS_BULLET
    impl_->gravityNoiseAmplitude = std::max(amplitude, 0.0F);
    impl_->gravityNoiseFrequency = std::max(frequency, 0.0F);
#else
    static_cast<void>(amplitude);
    static_cast<void>(frequency);
#endif
}

void MmdPhysics::setFloorCollision(bool enabled) {
#if LIBMMD_HAS_BULLET
    if (impl_->floorCollision == enabled)
        return;
    impl_->floorCollision = enabled;
    if (!enabled) {
        if (impl_->floorBody != nullptr)
            impl_->world->removeRigidBody(impl_->floorBody.get());
        impl_->floorBody.reset();
        impl_->floorMotionState.reset();
        impl_->floorShape.reset();
        return;
    }
    impl_->floorShape = std::make_unique<btStaticPlaneShape>(btVector3(0.0F, 1.0F, 0.0F), 0.0F);
    impl_->floorMotionState = std::make_unique<btDefaultMotionState>(btTransform::getIdentity());
    btRigidBody::btRigidBodyConstructionInfo info(0.0F, impl_->floorMotionState.get(), impl_->floorShape.get());
    impl_->floorBody = std::make_unique<btRigidBody>(info);
    impl_->world->addRigidBody(impl_->floorBody.get(), 1, -1);
#else
    static_cast<void>(enabled);
#endif
}

void MmdPhysics::setKinematicTransform(std::size_t body, const PhysicsTransform &value) {
#if LIBMMD_HAS_BULLET
    if (body >= impl_->bodies.size())
        throw std::out_of_range("PMX rigid body index");
    if (impl_->modes[body] != 0 || !finite(value))
        return;
    const auto world = transform(value);
    if (impl_->kinematicDirty[body] == 0) {
        impl_->kinematicStarts[body] = impl_->kinematicTargets[body];
        impl_->kinematicDirty[body] = 1;
    }
    impl_->kinematicTargets[body] = world;
#else
    static_cast<void>(body);
    static_cast<void>(value);
#endif
}

void MmdPhysics::teleportBody(std::size_t body, const PhysicsTransform &value) {
#if LIBMMD_HAS_BULLET
    if (body >= impl_->bodies.size())
        throw std::out_of_range("PMX rigid body index");
    if (!finite(value))
        return;
    const auto world = transform(value);
    auto &rigidBody = impl_->bodies[body];
    rigidBody->setWorldTransform(world);
    rigidBody->getMotionState()->setWorldTransform(world);
    rigidBody->setInterpolationWorldTransform(world);
    rigidBody->setLinearVelocity({0.0F, 0.0F, 0.0F});
    rigidBody->setAngularVelocity({0.0F, 0.0F, 0.0F});
    rigidBody->setInterpolationLinearVelocity({0.0F, 0.0F, 0.0F});
    rigidBody->setInterpolationAngularVelocity({0.0F, 0.0F, 0.0F});
    rigidBody->clearForces();
    rigidBody->activate(true);
    impl_->world->updateSingleAabb(rigidBody.get());
    impl_->kinematicStarts[body] = world;
    impl_->kinematicTargets[body] = world;
    impl_->kinematicDirty[body] = 0;
#else
    static_cast<void>(body);
    static_cast<void>(value);
#endif
}

void MmdPhysics::applyImpulse(std::size_t body, const Float3 &linear, const Float3 &angular, bool local) {
#if LIBMMD_HAS_BULLET
    if (body >= impl_->bodies.size())
        throw std::out_of_range("PMX rigid body index");
    if (!finiteVector(linear) || !finiteVector(angular))
        return;
    auto linearValue = vector(linear);
    auto angularValue = vector(angular);
    if (linearValue.length2() > 100.0F || angularValue.length2() > 100.0F)
        return;
    if (local) {
        const auto &basis = impl_->bodies[body]->getWorldTransform().getBasis();
        linearValue = basis * linearValue;
        angularValue = basis * angularValue;
    }
    impl_->bodies[body]->applyCentralImpulse(linearValue);
    impl_->bodies[body]->applyTorqueImpulse(angularValue);
    impl_->bodies[body]->activate(true);
#else
    static_cast<void>(body);
    static_cast<void>(linear);
    static_cast<void>(angular);
    static_cast<void>(local);
#endif
}

void MmdPhysics::clearMotion(std::size_t body) {
#if LIBMMD_HAS_BULLET
    if (body >= impl_->bodies.size())
        throw std::out_of_range("PMX rigid body index");
    impl_->bodies[body]->setLinearVelocity({0.0F, 0.0F, 0.0F});
    impl_->bodies[body]->setAngularVelocity({0.0F, 0.0F, 0.0F});
    impl_->bodies[body]->setInterpolationLinearVelocity({0.0F, 0.0F, 0.0F});
    impl_->bodies[body]->setInterpolationAngularVelocity({0.0F, 0.0F, 0.0F});
    impl_->bodies[body]->clearForces();
    impl_->bodies[body]->activate(true);
#else
    static_cast<void>(body);
#endif
}

PhysicsTransform MmdPhysics::bodyTransform(std::size_t body) const {
#if LIBMMD_HAS_BULLET
    if (body >= impl_->bodies.size())
        throw std::out_of_range("PMX rigid body index");
    btTransform value;
    impl_->bodies[body]->getMotionState()->getWorldTransform(value);
    return transform(value);
#else
    static_cast<void>(body);
    return {};
#endif
}

Float3 MmdPhysics::linearVelocity(std::size_t body) const {
#if LIBMMD_HAS_BULLET
    if (body >= impl_->bodies.size())
        throw std::out_of_range("PMX rigid body index");
    return vector(impl_->bodies[body]->getLinearVelocity());
#else
    static_cast<void>(body);
    return {};
#endif
}

Float3 MmdPhysics::angularVelocity(std::size_t body) const {
#if LIBMMD_HAS_BULLET
    if (body >= impl_->bodies.size())
        throw std::out_of_range("PMX rigid body index");
    return vector(impl_->bodies[body]->getAngularVelocity());
#else
    static_cast<void>(body);
    return {};
#endif
}

const PhysicsStepStats &MmdPhysics::stepStats() const noexcept {
    return impl_->stats;
}

} // namespace mmd
