#include "ashiato_test_support.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

struct CountingPositionTraits {
    using Quantized = Position;
    static int serialize_calls;
    static int deserialize_calls;

    static void quantize(const Position& value, Quantized& out) {
        out = value;
    }

    static Position dequantize(const Quantized& value) {
        return value;
    }

    static void serialize(
        const Quantized* previous,
        const Quantized& current,
        ashiato::BitBuffer& out,
        ashiato::ComponentSerializationContext&) {
        ++serialize_calls;
        if (previous == nullptr) {
            out.write_bits(current.x, 32U);
            out.write_bits(current.y, 32U);
            return;
        }
        out.write_bits(current.x - previous->x, 16U);
        out.write_bits(current.y - previous->y, 16U);
    }

    static bool deserialize(
        ashiato::BitBuffer& in,
        const Quantized* previous,
        Quantized& out,
        ashiato::ComponentSerializationContext&) {
        ++deserialize_calls;
        if (previous == nullptr) {
            out.x = static_cast<int>(in.read_bits(32U));
            out.y = static_cast<int>(in.read_bits(32U));
            return true;
        }
        out.x = previous->x + static_cast<int>(in.read_bits(16U));
        out.y = previous->y + static_cast<int>(in.read_bits(16U));
        return true;
    }
};

int CountingPositionTraits::serialize_calls = 0;
int CountingPositionTraits::deserialize_calls = 0;

struct UnreadPositionTraits : CountingPositionTraits {
    static bool deserialize(ashiato::BitBuffer&, const Quantized*, Quantized& out, ashiato::ComponentSerializationContext&) {
        out = Position{};
        return true;
    }
};

struct OverAlignedPersistentComponent {
    int value = 0;
};

struct OverAlignedPersistentTraits {
    struct alignas(256) Quantized {
        std::int32_t value = 0;
    };

    static bool all_aligned;

    static bool is_aligned(const Quantized* value) {
        if (value == nullptr) {
            return true;
        }
        return (reinterpret_cast<std::uintptr_t>(value) % alignof(Quantized)) == 0U;
    }

    static void quantize(const OverAlignedPersistentComponent& value, Quantized& out) {
        out = Quantized{};
        out.value = static_cast<std::int32_t>(value.value);
    }

    static OverAlignedPersistentComponent dequantize(const Quantized& value) {
        all_aligned = all_aligned && is_aligned(&value);
        return OverAlignedPersistentComponent{static_cast<int>(value.value)};
    }

    static void serialize(
        const Quantized* previous,
        const Quantized& current,
        ashiato::BitBuffer& out,
        ashiato::ComponentSerializationContext&) {
        all_aligned = all_aligned && is_aligned(previous) && is_aligned(&current);
        const std::int32_t delta = previous == nullptr ? current.value : current.value - previous->value;
        out.write_bits(delta, 32U);
    }

    static bool deserialize(
        ashiato::BitBuffer& in,
        const Quantized* previous,
        Quantized& out,
        ashiato::ComponentSerializationContext&) {
        all_aligned = all_aligned && is_aligned(previous) && is_aligned(&out);
        const auto delta = static_cast<std::int32_t>(in.read_bits(32U));
        out.value = previous == nullptr ? delta : previous->value + delta;
        return true;
    }
};

bool OverAlignedPersistentTraits::all_aligned = true;

struct ContextPositionSerializationTraits {
    using Quantized = Position;

    static void quantize(const Position& value, Quantized& out) {
        out = value;
    }

    static Position dequantize(const Quantized& value) {
        return value;
    }

    static void serialize(
        const Quantized*,
        const Quantized& current,
        ashiato::BitBuffer& out,
        ashiato::ComponentSerializationContext& context) {
        auto* counter = static_cast<int*>(context.userContext);
        if (counter != nullptr) {
            ++(*counter);
        }
        out.write_bits(current.x, 32U);
        out.write_bits(current.y, 32U);
    }

    static bool deserialize(
        ashiato::BitBuffer& in,
        const Quantized*,
        Quantized& out,
        ashiato::ComponentSerializationContext& context) {
        auto* counter = static_cast<int*>(context.userContext);
        if (counter != nullptr) {
            *counter += 10;
        }
        out.x = static_cast<int>(in.read_bits(32U));
        out.y = static_cast<int>(in.read_bits(32U));
        return true;
    }
};

struct NativeRebindPosition {
    int x = 0;
};

struct NativeRebindVelocity {
    int dx = 0;
};

template <typename T>
T read_native_value(const std::string& bytes, std::size_t& cursor) {
    T value{};
    REQUIRE(cursor + sizeof(T) <= bytes.size());
    std::memcpy(&value, bytes.data() + cursor, sizeof(T));
    cursor += sizeof(T);
    return value;
}

void skip_native_string(const std::string& bytes, std::size_t& cursor) {
    const auto size = read_native_value<std::uint64_t>(bytes, cursor);
    REQUIRE(cursor + static_cast<std::size_t>(size) <= bytes.size());
    cursor += static_cast<std::size_t>(size);
}

void skip_native_component_record(const std::string& bytes, std::size_t& cursor) {
    (void)read_native_value<std::uint64_t>(bytes, cursor); // entity
    skip_native_string(bytes, cursor);
    (void)read_native_value<std::uint64_t>(bytes, cursor); // size
    (void)read_native_value<std::uint64_t>(bytes, cursor); // alignment
    (void)read_native_value<std::uint8_t>(bytes, cursor);  // trivially copyable
    (void)read_native_value<std::uint8_t>(bytes, cursor);  // tag
    (void)read_native_value<std::uint8_t>(bytes, cursor);  // singleton
    (void)read_native_value<std::uint64_t>(bytes, cursor); // type id
    (void)read_native_value<std::uint32_t>(bytes, cursor); // primitive

    const auto field_count = read_native_value<std::uint64_t>(bytes, cursor);
    for (std::uint64_t field = 0; field < field_count; ++field) {
        skip_native_string(bytes, cursor);
        (void)read_native_value<std::uint64_t>(bytes, cursor); // offset
        (void)read_native_value<std::uint64_t>(bytes, cursor); // type entity
        (void)read_native_value<std::uint64_t>(bytes, cursor); // count
    }
}

void zero_native_typed_component_table(std::string& bytes) {
    std::size_t cursor = 0;
    (void)read_native_value<std::uint32_t>(bytes, cursor); // magic
    (void)read_native_value<std::uint32_t>(bytes, cursor); // version
    (void)read_native_value<std::uint32_t>(bytes, cursor); // kind
    (void)read_native_value<std::uint8_t>(bytes, cursor);  // has entities
    (void)read_native_value<std::uint64_t>(bytes, cursor); // baseline token
    (void)read_native_value<std::uint64_t>(bytes, cursor); // state token
    (void)read_native_value<std::uint32_t>(bytes, cursor); // free head
    (void)read_native_value<std::uint64_t>(bytes, cursor); // singleton entity
    (void)read_native_value<std::uint64_t>(bytes, cursor); // system tag
    for (std::size_t primitive = 0; primitive < 9U; ++primitive) {
        (void)read_native_value<std::uint64_t>(bytes, cursor);
    }

    const auto entity_count = read_native_value<std::uint64_t>(bytes, cursor);
    cursor += static_cast<std::size_t>(entity_count) * sizeof(std::uint64_t);
    REQUIRE(cursor <= bytes.size());

    const auto component_count = read_native_value<std::uint64_t>(bytes, cursor);
    for (std::uint64_t component = 0; component < component_count; ++component) {
        (void)read_native_value<std::uint32_t>(bytes, cursor);
        skip_native_component_record(bytes, cursor);
    }

    const auto typed_count = read_native_value<std::uint64_t>(bytes, cursor);
    REQUIRE(cursor + static_cast<std::size_t>(typed_count) * sizeof(std::uint64_t) <= bytes.size());
    for (std::uint64_t typed = 0; typed < typed_count; ++typed) {
        const std::uint64_t zero = 0;
        std::memcpy(&bytes[cursor], &zero, sizeof(zero));
        cursor += sizeof(zero);
    }
}

struct CountingDirtyFrameListener : ashiato::RegistryDirtyFrameBroadcastListener {
    int calls = 0;

    void on_registry_dirty_frame(const ashiato::RegistryDirtyFrame&) override {
        ++calls;
    }
};

struct SubscribingDirtyFrameListener : ashiato::RegistryDirtyFrameBroadcastListener {
    ashiato::RegistryDirtyFrameBroadcaster* broadcaster = nullptr;
    CountingDirtyFrameListener* target = nullptr;
    std::vector<ashiato::RegistryDirtyFrameBroadcastSubscription>* subscriptions = nullptr;
    bool subscribed = false;

    void on_registry_dirty_frame(const ashiato::RegistryDirtyFrame&) override {
        if (subscribed) {
            return;
        }
        subscribed = true;
        for (std::size_t index = 0; index < 128; ++index) {
            subscriptions->push_back(broadcaster->subscribe(*target));
        }
    }
};

struct CancelingDirtyFrameListener : ashiato::RegistryDirtyFrameBroadcastListener {
    ashiato::RegistryDirtyFrameBroadcaster* broadcaster = nullptr;
    CountingDirtyFrameListener* target = nullptr;
    bool subscribed = false;

    void on_registry_dirty_frame(const ashiato::RegistryDirtyFrame&) override {
        if (subscribed) {
            return;
        }
        subscribed = true;
        auto subscription = broadcaster->subscribe(*target);
        subscription.reset();
    }
};

struct NestedBroadcastListener : ashiato::RegistryDirtyFrameBroadcastListener {
    ashiato::RegistryDirtyFrameBroadcaster* broadcaster = nullptr;
    CountingDirtyFrameListener* target = nullptr;
    std::vector<ashiato::RegistryDirtyFrameBroadcastSubscription>* subscriptions = nullptr;
    bool nested = false;

    void on_registry_dirty_frame(const ashiato::RegistryDirtyFrame& frame) override {
        if (nested) {
            return;
        }
        nested = true;
        subscriptions->push_back(broadcaster->subscribe(*target));
        broadcaster->broadcast(frame.registry);
    }
};

struct ThrowingSubscribingDirtyFrameListener : ashiato::RegistryDirtyFrameBroadcastListener {
    ashiato::RegistryDirtyFrameBroadcaster* broadcaster = nullptr;
    CountingDirtyFrameListener* target = nullptr;
    std::vector<ashiato::RegistryDirtyFrameBroadcastSubscription>* subscriptions = nullptr;
    bool should_throw = true;

    void on_registry_dirty_frame(const ashiato::RegistryDirtyFrame&) override {
        if (!should_throw) {
            return;
        }
        should_throw = false;
        subscriptions->push_back(broadcaster->subscribe(*target));
        throw std::runtime_error("listener failed");
    }
};

}  // namespace

TEST_CASE("registry snapshots restore entities components metadata groups singletons and dirty bits") {
    ashiato::Registry registry;
    const ashiato::Entity position_component = registry.register_component<Position>("Position");
    registry.register_component<Velocity>("Velocity");
    const ashiato::Entity game_time_component = registry.register_component<GameTime>("GameTime");

    REQUIRE(registry.set_component_fields(
        position_component,
        {ashiato::ComponentField{"x", offsetof(Position, x), registry.primitive_type(ashiato::PrimitiveType::I32), 1}}));

    registry.declare_owned_group<Position, Velocity>();

    const ashiato::Entity kept = registry.create();
    const ashiato::Entity removed_before_snapshot = registry.create();
    REQUIRE(registry.add<Position>(kept, Position{1, 2}) != nullptr);
    REQUIRE(registry.add<Velocity>(kept, Velocity{3.0f, 4.0f}) != nullptr);
    REQUIRE(registry.clear_dirty<Position>(kept));
    registry.write<GameTime>().tick = 7;
    REQUIRE(registry.destroy(removed_before_snapshot));

    auto snapshot = registry.create_snapshot();

    const ashiato::Entity reused_after_snapshot = registry.create();
    REQUIRE(ashiato::Registry::entity_index(reused_after_snapshot) == ashiato::Registry::entity_index(removed_before_snapshot));
    REQUIRE(registry.add<Position>(reused_after_snapshot, Position{9, 9}) != nullptr);
    REQUIRE(registry.remove<Velocity>(kept));
    registry.write<Position>(kept).x = 42;
    registry.write<GameTime>().tick = 99;
    registry.register_component<Health>("Health");

    registry.restore_snapshot(snapshot);

    REQUIRE(registry.alive(kept));
    REQUIRE_FALSE(registry.alive(reused_after_snapshot));
    REQUIRE(registry.get<Position>(kept).x == 1);
    REQUIRE(registry.get<Position>(kept).y == 2);
    REQUIRE(registry.get<Velocity>(kept).dx == 3.0f);
    REQUIRE(registry.get<Velocity>(kept).dy == 4.0f);
    REQUIRE_FALSE(registry.is_dirty<Position>(kept));
    REQUIRE(registry.is_dirty<Velocity>(kept));
    REQUIRE(registry.component<Position>() == position_component);
    REQUIRE(registry.component<GameTime>() == game_time_component);
    REQUIRE(registry.get<GameTime>().tick == 7);
    REQUIRE(registry.is_dirty<GameTime>());
    REQUIRE_THROWS_AS(registry.component<Health>(), std::logic_error);

    const std::vector<ashiato::ComponentField>* fields = registry.component_fields(position_component);
    REQUIRE(fields != nullptr);
    REQUIRE(fields->size() == 1);
    REQUIRE((*fields)[0].name == "x");

    std::vector<ashiato::Entity> grouped;
    registry.view<Position, Velocity>().each([&](ashiato::Entity entity, Position&, Velocity&) {
        grouped.push_back(entity);
    });
    REQUIRE(grouped == std::vector<ashiato::Entity>{kept});

    const ashiato::Entity reused_after_restore = registry.create();
    REQUIRE(reused_after_restore == reused_after_snapshot);
}

TEST_CASE("registry snapshots restore tag presence and dirty bits") {
    ashiato::Registry registry;
    const ashiato::Entity active_tag = registry.register_component<Active>("Active");
    const ashiato::Entity entity = registry.create();
    REQUIRE(registry.add<Active>(entity));
    REQUIRE(registry.clear_dirty<Active>(entity));

    auto snapshot = registry.create_snapshot();

    REQUIRE(registry.remove<Active>(entity));
    REQUIRE_FALSE(registry.has<Active>(entity));

    registry.restore_snapshot(snapshot);

    REQUIRE(registry.component<Active>() == active_tag);
    REQUIRE(registry.has<Active>(entity));
    REQUIRE_FALSE(registry.is_dirty<Active>(entity));
}

TEST_CASE("registry snapshots deep copy copyable non-trivial component storage") {
    ashiato::Registry registry;
    registry.register_component<CopyableName>("CopyableName");

    const ashiato::Entity entity = registry.create();
    REQUIRE(registry.add<CopyableName>(entity, CopyableName{"before"}) != nullptr);

    auto snapshot = registry.create_snapshot();
    registry.write<CopyableName>(entity).value = "after";

    registry.restore_snapshot(snapshot);

    REQUIRE(registry.get<CopyableName>(entity).value == "before");
    registry.write<CopyableName>(entity).value = "restored";
    registry.restore_snapshot(snapshot);
    REQUIRE(registry.get<CopyableName>(entity).value == "before");
}

TEST_CASE("registry snapshots reject move-only non-trivial component storage") {
    ashiato::Registry registry;
    registry.register_component<std::unique_ptr<int>>("OwnedInt");

    const ashiato::Entity entity = registry.create();
    REQUIRE(registry.add<std::unique_ptr<int>>(entity, new int(5)) != nullptr);

    REQUIRE_THROWS_AS(registry.create_snapshot(), std::logic_error);
}

TEST_CASE("restoring a registry snapshot leaves registered jobs unchanged") {
    ashiato::Registry registry;
    registry.register_component<Position>("Position");

    const ashiato::Entity entity = registry.create();
    REQUIRE(registry.add<Position>(entity, Position{1, 0}) != nullptr);

    int calls = 0;
    registry.job<Position>(0).each([&](ashiato::Registry::View<Position>& view, ashiato::Entity current, Position&) {
        ++calls;
        view.write<Position>(current).x += 1;
    });

    auto snapshot = registry.create_snapshot();
    REQUIRE(registry.add<Position>(entity, Position{10, 0}) != nullptr);

    registry.restore_snapshot(snapshot);
    registry.run_jobs();

    REQUIRE(calls == 1);
    REQUIRE(registry.get<Position>(entity).x == 2);
}

TEST_CASE("registry snapshots exclude system-tagged job bookkeeping entities") {
    ashiato::Registry registry;
    registry.register_component<Position>("Position");

    const ashiato::Entity entity = registry.create();
    REQUIRE(registry.add<Position>(entity, Position{1, 0}) != nullptr);

    int calls = 0;
    const ashiato::Entity job = registry.job<Position>(0).each([&](ashiato::Entity, Position&) {
        ++calls;
    });
    REQUIRE(registry.add<Position>(job, Position{99, 0}) != nullptr);

    auto snapshot = registry.create_snapshot();

    (void)registry.write<Position>(entity);
    registry.write<Position>(entity).x = 7;
    registry.write<Position>(job).x = 100;

    registry.restore_snapshot(snapshot);

    REQUIRE(registry.alive(job));
    REQUIRE(registry.has(job, registry.system_tag()));
    REQUIRE(registry.get<Position>(entity).x == 1);
    REQUIRE_FALSE(registry.contains<Position>(job));

    const ashiato::JobSchedule schedule = ashiato::Orchestrator(registry).schedule();
    REQUIRE(schedule.stages.size() == 1);
    REQUIRE(schedule.stages[0].jobs == std::vector<ashiato::Entity>{job});

    registry.run_jobs();
    REQUIRE(calls == 1);
}

TEST_CASE("registry full snapshots write read and restore from in-memory snapshot native format") {
    ashiato::Registry source;
    const ashiato::Entity position_component = source.register_component<Position>("Position");
    source.register_component<Velocity>("Velocity");
    source.register_component<Active>("Active");
    source.register_component<GameTime>("GameTime");
    REQUIRE(source.set_component_fields(
        position_component,
        {ashiato::ComponentField{"x", offsetof(Position, x), source.primitive_type(ashiato::PrimitiveType::I32), 1}}));

    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<Position>(entity, Position{3, 4}) != nullptr);
    REQUIRE(source.add<Velocity>(entity, Velocity{1.5f, 2.5f}) != nullptr);
    REQUIRE(source.add<Active>(entity));
    REQUIRE(source.clear_dirty<Position>(entity));
    source.write<GameTime>().tick = 99;

    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    source.create_snapshot().write(stream);

    ashiato::Registry::Snapshot loaded = ashiato::Registry::Snapshot::read(stream);
    ashiato::Registry restored;
    restored.restore_snapshot(loaded);

    REQUIRE(restored.alive(entity));
    REQUIRE(restored.component<Position>() == position_component);
    REQUIRE(restored.get<Position>(entity).x == 3);
    REQUIRE(restored.get<Position>(entity).y == 4);
    REQUIRE(restored.get<Velocity>(entity).dx == 1.5f);
    REQUIRE(restored.has<Active>(entity));
    REQUIRE_FALSE(restored.is_dirty<Position>(entity));
    REQUIRE(restored.is_dirty<Velocity>(entity));
    REQUIRE(restored.get<GameTime>().tick == 99);
    REQUIRE(restored.is_dirty<GameTime>());
    REQUIRE(restored.component_fields(position_component)->size() == 1);
}

TEST_CASE("native snapshot restore rebinds typed components by registered names") {
    ashiato::Registry source;
    const ashiato::Entity position_component =
        source.register_component<NativeRebindPosition>("NativeRebindPosition");
    const ashiato::Entity velocity_component =
        source.register_component<NativeRebindVelocity>("NativeRebindVelocity");

    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<NativeRebindPosition>(entity, NativeRebindPosition{11}) != nullptr);
    REQUIRE(source.add<NativeRebindVelocity>(entity, NativeRebindVelocity{22}) != nullptr);

    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    source.create_snapshot().write_native(stream);
    std::string bytes = stream.str();
    zero_native_typed_component_table(bytes);

    std::stringstream patched(bytes, std::ios::in | std::ios::out | std::ios::binary);
    ashiato::Registry::Snapshot loaded = ashiato::Registry::Snapshot::read_native(patched);
    ashiato::Registry restored;
    restored.restore_snapshot(loaded);

    REQUIRE(restored.component<NativeRebindPosition>() == position_component);
    REQUIRE(restored.component<NativeRebindVelocity>() == velocity_component);
    REQUIRE(restored.get<NativeRebindPosition>(entity).x == 11);
    REQUIRE(restored.get<NativeRebindVelocity>(entity).dx == 22);
}

TEST_CASE("registry delta snapshots write read and restore from in-memory snapshot native format") {
    ashiato::Registry source;
    source.register_component<Position>("Position");
    source.register_component<Velocity>("Velocity");
    source.register_component<Active>("Active");

    const ashiato::Entity updated = source.create();
    const ashiato::Entity removed_component = source.create();
    const ashiato::Entity destroyed = source.create();
    REQUIRE(source.add<Position>(updated, Position{1, 1}) != nullptr);
    REQUIRE(source.add<Velocity>(updated, Velocity{1.0f, 1.0f}) != nullptr);
    REQUIRE(source.add<Position>(removed_component, Position{2, 2}) != nullptr);
    REQUIRE(source.add<Velocity>(removed_component, Velocity{2.0f, 2.0f}) != nullptr);
    REQUIRE(source.add<Position>(destroyed, Position{3, 3}) != nullptr);
    REQUIRE(source.add<Active>(destroyed));
    source.clear_all_dirty<Position>();
    source.clear_all_dirty<Velocity>();
    source.clear_all_dirty<Active>();

    auto baseline = source.create_snapshot();
    ashiato::Registry replay;
    replay.register_component<Position>("Position");
    replay.register_component<Velocity>("Velocity");
    replay.register_component<Active>("Active");
    replay.restore_snapshot(baseline);

    source.write<Position>(updated).x = 10;
    REQUIRE(source.remove<Velocity>(removed_component));
    REQUIRE(source.destroy(destroyed));

    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    source.create_delta_snapshot(baseline).write(stream);

    ashiato::Registry::DeltaSnapshot loaded = ashiato::Registry::DeltaSnapshot::read(stream);
    replay.restore_delta_snapshot(loaded);

    REQUIRE(replay.get<Position>(updated).x == 10);
    REQUIRE(replay.get<Position>(updated).y == 1);
    REQUIRE_FALSE(replay.contains<Velocity>(removed_component));
    REQUIRE_FALSE(replay.alive(destroyed));
    REQUIRE_FALSE(replay.contains<Position>(destroyed));
    REQUIRE_FALSE(replay.has<Active>(destroyed));
    REQUIRE(replay.is_dirty<Position>(updated));
    REQUIRE(replay.is_dirty<Velocity>(removed_component));
}

TEST_CASE("registry in-memory snapshot native format component filters include and exclude storage") {
    ashiato::Registry source;
    source.register_component<Position>("Position");
    source.register_component<Velocity>("Velocity");

    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<Position>(entity, Position{8, 9}) != nullptr);
    REQUIRE(source.add<Velocity>(entity, Velocity{3.0f, 4.0f}) != nullptr);

    ashiato::SnapshotComponentOptions options;
    options.include_components.push_back(source.component<Position>());
    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    source.create_snapshot().write(stream, options);

    ashiato::Registry restored;
    restored.restore_snapshot(ashiato::Registry::Snapshot::read(stream));

    REQUIRE(restored.contains<Position>(entity));
    REQUIRE(restored.get<Position>(entity).x == 8);
    REQUIRE_THROWS_AS(restored.component<Velocity>(), std::logic_error);
}

TEST_CASE("registry in-memory snapshot native format rejects selected non-trivial component storage") {
    ashiato::Registry source;
    source.register_component<Position>("Position");
    source.register_component<CopyableName>("CopyableName");

    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<Position>(entity, Position{1, 2}) != nullptr);
    REQUIRE(source.add<CopyableName>(entity, CopyableName{"not raw serializable"}) != nullptr);

    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    REQUIRE_THROWS_AS(source.create_snapshot().write(stream), std::logic_error);

    ashiato::SnapshotComponentOptions options;
    options.include_components.push_back(source.component<Position>());
    std::stringstream filtered(std::ios::in | std::ios::out | std::ios::binary);
    REQUIRE_NOTHROW(source.create_snapshot().write(filtered, options));
}

TEST_CASE("registry in-memory snapshot native format read rejects invalid headers") {
    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    stream.write("bad", 3);
    REQUIRE_THROWS_AS(ashiato::Registry::Snapshot::read(stream), std::runtime_error);
}

TEST_CASE("registry in-memory delta and native snapshot reads reject invalid headers") {
    std::stringstream delta_stream(std::ios::in | std::ios::out | std::ios::binary);
    delta_stream.write("bad", 3);
    REQUIRE_THROWS_AS(ashiato::Registry::DeltaSnapshot::read(delta_stream), std::runtime_error);

    std::stringstream native_stream(std::ios::in | std::ios::out | std::ios::binary);
    native_stream.write("bad", 3);
    REQUIRE_THROWS_AS(ashiato::Registry::Snapshot::read_native(native_stream), std::runtime_error);

    std::stringstream native_delta_stream(std::ios::in | std::ios::out | std::ios::binary);
    native_delta_stream.write("bad", 3);
    REQUIRE_THROWS_AS(ashiato::Registry::DeltaSnapshot::read_native(native_delta_stream), std::runtime_error);
}

TEST_CASE("registry in-memory snapshot reads reject truncated payloads") {
    ashiato::Registry source;
    source.register_component<Position>("Position");
    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<Position>(entity, Position{1, 2}) != nullptr);

    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    source.create_snapshot().write(stream);
    std::string bytes = stream.str();
    REQUIRE(bytes.size() > 8U);
    bytes.resize(bytes.size() - 3U);

    std::stringstream truncated(bytes, std::ios::in | std::ios::out | std::ios::binary);
    REQUIRE_THROWS_AS(ashiato::Registry::Snapshot::read(truncated), std::runtime_error);
}

TEST_CASE("persistent full snapshots use component serialization and restore through schema names") {
    ashiato::ComponentSerializationRegistry serialization;
    ashiato::Registry source;
    serialization.register_component<Position, CountingPositionTraits>(source, "Position");
    serialization.register_component<Velocity>(source, "Velocity");
    serialization.register_component<GameTime>(source, "GameTime");
    source.register_component<Active>("Active");

    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<Position>(entity, Position{3, 4}) != nullptr);
    REQUIRE(source.add<Velocity>(entity, Velocity{1.5f, 2.5f}) != nullptr);
    REQUIRE(source.add<Active>(entity));
    REQUIRE(source.clear_dirty<Position>(entity));
    source.write<GameTime>().tick = 77;

    ashiato::Registry schema;
    serialization.register_component<Position, CountingPositionTraits>(schema, "Position");
    serialization.register_component<Velocity>(schema, "Velocity");
    serialization.register_component<GameTime>(schema, "GameTime");
    schema.register_component<Active>("Active");

    CountingPositionTraits::serialize_calls = 0;
    CountingPositionTraits::deserialize_calls = 0;
    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    ashiato::write_persistent_snapshot(stream, source.create_snapshot(), serialization);

    ashiato::Registry::Snapshot loaded = ashiato::read_persistent_snapshot(stream, schema, serialization);
    ashiato::Registry restored;
    restored.restore_snapshot(loaded);

    REQUIRE(restored.alive(entity));
    REQUIRE(restored.get<Position>(entity).x == 3);
    REQUIRE(restored.get<Position>(entity).y == 4);
    REQUIRE(restored.get<Velocity>(entity).dx == 1.5f);
    REQUIRE(restored.has<Active>(entity));
    REQUIRE_FALSE(restored.is_dirty<Position>(entity));
    REQUIRE(restored.get<GameTime>().tick == 77);
    REQUIRE(CountingPositionTraits::serialize_calls == 1);
    REQUIRE(CountingPositionTraits::deserialize_calls == 1);
}

TEST_CASE("component serialization ops use raw quantized bytes and user context") {
    ashiato::ComponentSerializationOps ops =
        ashiato::make_component_serialization_ops<Position, ContextPositionSerializationTraits>("Position");

    Position source{7, 9};
    std::array<std::uint8_t, sizeof(Position)> quantized{};
    ops.quantize(&source, quantized.data());

    int context_calls = 0;
    ashiato::ComponentSerializationContext context{&context_calls};
    ashiato::BitBuffer payload;
    ops.serialize(nullptr, quantized.data(), payload, context);
    REQUIRE(context_calls == 1);

    std::array<std::uint8_t, sizeof(Position)> decoded{};
    REQUIRE(ops.deserialize(payload, nullptr, decoded.data(), context));
    REQUIRE(context_calls == 11);

    Position restored{};
    ops.dequantize(decoded.data(), &restored);
    REQUIRE(restored.x == 7);
    REQUIRE(restored.y == 9);
}

TEST_CASE("dirty snapshot tracker owns full and delta baseline cadence") {
    ashiato::Registry registry;
    registry.register_component<Position>("Position");
    const ashiato::Entity entity = registry.create();

    std::vector<ashiato::DirtySnapshotFrameKind> frames;
    ashiato::DirtySnapshotTrackerOptions options;
    options.full_snapshot_interval_dirty_frames = 3;
    const ashiato::Entity included_component = registry.component<Position>();
    options.component_options.include_components.push_back(included_component);
    options.write = [&](const ashiato::DirtySnapshotFrame& frame) {
        frames.push_back(frame.kind);
        REQUIRE(frame.registry == &registry);
        REQUIRE(frame.component_options != nullptr);
        REQUIRE(frame.component_options->include_components == std::vector<ashiato::Entity>{included_component});
        if (frame.kind == ashiato::DirtySnapshotFrameKind::Full) {
            REQUIRE(frame.full != nullptr);
            REQUIRE(frame.delta == nullptr);
        } else {
            REQUIRE(frame.full == nullptr);
            REQUIRE(frame.delta != nullptr);
        }
    };

    ashiato::DirtySnapshotTracker tracker(std::move(options));
    ashiato::RegistryDirtyFrameBroadcaster broadcaster;
    auto subscription = broadcaster.subscribe(tracker);

    REQUIRE(registry.add<Position>(entity, Position{1, 1}) != nullptr);
    broadcaster.broadcast(registry);
    REQUIRE_FALSE(registry.is_dirty<Position>(entity));

    registry.write<Position>(entity).x = 2;
    broadcaster.broadcast(registry);

    registry.write<Position>(entity).x = 3;
    broadcaster.broadcast(registry);

    REQUIRE(subscription.active());
    REQUIRE(frames.size() == 3);
    REQUIRE(frames[0] == ashiato::DirtySnapshotFrameKind::Full);
    REQUIRE(frames[1] == ashiato::DirtySnapshotFrameKind::Delta);
    REQUIRE(frames[2] == ashiato::DirtySnapshotFrameKind::Full);
}

TEST_CASE("delta restore clears a baseline removal tombstone when the same entity generation is re-added") {
    ashiato::Registry source;
    source.register_component<Position>("Position");
    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<Position>(entity, Position{1, 2}) != nullptr);
    source.clear_all_dirty<Position>();
    REQUIRE(source.remove<Position>(entity));
    const auto baseline = source.create_snapshot();

    REQUIRE(source.add<Position>(entity, Position{3, 4}) != nullptr);
    const auto delta = source.create_delta_snapshot(baseline);

    ashiato::Registry replay;
    replay.register_component<Position>("Position");
    replay.restore_snapshot(baseline);
    replay.restore_delta_snapshot(delta);

    std::vector<ashiato::Registry::ComponentRemoval> removals;
    replay.each_removed<Position>([&](ashiato::Registry::ComponentRemoval removal) {
        removals.push_back(removal);
    });
    REQUIRE(removals.empty());
    REQUIRE(replay.get<Position>(entity).x == 3);
}

TEST_CASE("dirty frame listeners can subscribe during broadcast") {
    ashiato::Registry registry;
    ashiato::RegistryDirtyFrameBroadcaster broadcaster;
    CountingDirtyFrameListener counting_listener;
    std::vector<ashiato::RegistryDirtyFrameBroadcastSubscription> subscriptions;

    SubscribingDirtyFrameListener subscribing_listener;
    subscribing_listener.broadcaster = &broadcaster;
    subscribing_listener.target = &counting_listener;
    subscribing_listener.subscriptions = &subscriptions;

    subscriptions.push_back(broadcaster.subscribe(subscribing_listener));
    subscriptions.push_back(broadcaster.subscribe(counting_listener));

    broadcaster.broadcast(registry);
    REQUIRE(counting_listener.calls == 1);

    broadcaster.broadcast(registry);
    REQUIRE(counting_listener.calls == 130);
}

TEST_CASE("dirty frame subscriptions canceled while pending are never inserted") {
    ashiato::Registry registry;
    ashiato::RegistryDirtyFrameBroadcaster broadcaster;
    CountingDirtyFrameListener counting_listener;
    CancelingDirtyFrameListener canceling_listener;
    canceling_listener.broadcaster = &broadcaster;
    canceling_listener.target = &counting_listener;

    auto subscription = broadcaster.subscribe(canceling_listener);
    broadcaster.broadcast(registry);
    broadcaster.broadcast(registry);

    REQUIRE(subscription.active());
    REQUIRE(counting_listener.calls == 0);
}

TEST_CASE("dirty frame subscriptions remain pending through nested broadcasts") {
    ashiato::Registry registry;
    ashiato::RegistryDirtyFrameBroadcaster broadcaster;
    CountingDirtyFrameListener counting_listener;
    std::vector<ashiato::RegistryDirtyFrameBroadcastSubscription> subscriptions;
    NestedBroadcastListener nested_listener;
    nested_listener.broadcaster = &broadcaster;
    nested_listener.target = &counting_listener;
    nested_listener.subscriptions = &subscriptions;

    subscriptions.push_back(broadcaster.subscribe(nested_listener));
    broadcaster.broadcast(registry);
    REQUIRE(counting_listener.calls == 0);

    broadcaster.broadcast(registry);
    REQUIRE(counting_listener.calls == 1);
}

TEST_CASE("dirty frame subscriptions are inserted after a listener throws") {
    ashiato::Registry registry;
    ashiato::RegistryDirtyFrameBroadcaster broadcaster;
    CountingDirtyFrameListener counting_listener;
    std::vector<ashiato::RegistryDirtyFrameBroadcastSubscription> subscriptions;
    ThrowingSubscribingDirtyFrameListener throwing_listener;
    throwing_listener.broadcaster = &broadcaster;
    throwing_listener.target = &counting_listener;
    throwing_listener.subscriptions = &subscriptions;

    subscriptions.push_back(broadcaster.subscribe(throwing_listener));
    REQUIRE_THROWS_AS(broadcaster.broadcast(registry), std::runtime_error);
    REQUIRE(counting_listener.calls == 0);

    broadcaster.broadcast(registry);
    REQUIRE(counting_listener.calls == 1);
}

TEST_CASE("delta snapshots apply a component added and removed since the baseline") {
    ashiato::Registry source;
    source.register_component<Position>("Position");
    source.register_component<Active>("Active");
    const ashiato::Entity entity = source.create();
    const auto baseline = source.create_snapshot();
    ashiato::Registry replay;
    replay.register_component<Position>("Position");
    replay.register_component<Active>("Active");
    replay.restore_snapshot(baseline);

    REQUIRE(source.add<Position>(entity, Position{1, 2}) != nullptr);
    REQUIRE(source.remove<Position>(entity));
    REQUIRE(source.add<Active>(entity));
    REQUIRE(source.remove<Active>(entity));
    replay.restore_delta_snapshot(source.create_delta_snapshot(baseline));

    REQUIRE(replay.alive(entity));
    REQUIRE_FALSE(replay.contains<Position>(entity));
    REQUIRE_FALSE(replay.has<Active>(entity));
}

TEST_CASE("persistent delta snapshots encode values against an in-memory baseline that a reader loads from bytes") {
    ashiato::ComponentSerializationRegistry serialization;
    ashiato::Registry source;
    serialization.register_component<Position, CountingPositionTraits>(source, "Position");
    const ashiato::Entity moved = source.create();
    const ashiato::Entity still = source.create();
    REQUIRE(source.add<Position>(moved, Position{1, 1}) != nullptr);
    REQUIRE(source.add<Position>(still, Position{2, 2}) != nullptr);
    source.clear_all_dirty<Position>();

    std::stringstream full_stream(std::ios::in | std::ios::out | std::ios::binary);
    ashiato::write_persistent_snapshot(full_stream, source.create_snapshot(), serialization);
    const auto baseline = source.create_snapshot();
    source.write<Position>(moved).x = 10;

    std::stringstream delta_stream(std::ios::in | std::ios::out | std::ios::binary);
    ashiato::write_persistent_delta_snapshot(delta_stream, source.create_delta_snapshot(baseline), baseline, serialization);

    ashiato::Registry schema;
    serialization.register_component<Position, CountingPositionTraits>(schema, "Position");
    const auto loaded_baseline = ashiato::read_persistent_snapshot(full_stream, schema, serialization);
    const auto delta = ashiato::read_persistent_delta_snapshot(delta_stream, schema, loaded_baseline, serialization);
    ashiato::Registry replay;
    serialization.register_component<Position, CountingPositionTraits>(replay, "Position");
    replay.restore_snapshot(loaded_baseline);
    replay.restore_delta_snapshot(delta);

    REQUIRE(replay.get<Position>(moved).x == 10);
    REQUIRE(replay.get<Position>(moved).y == 1);
    REQUIRE(replay.get<Position>(still).x == 2);
}

TEST_CASE("persistent snapshots write the dirty flag of each row") {
    ashiato::ComponentSerializationRegistry serialization;
    ashiato::Registry source;
    serialization.register_component<Position>(source, "Position");
    const ashiato::Entity clean = source.create();
    const ashiato::Entity dirty = source.create();
    REQUIRE(source.add<Position>(clean, Position{1, 1}) != nullptr);
    REQUIRE(source.add<Position>(dirty, Position{2, 2}) != nullptr);
    source.clear_all_dirty<Position>();
    source.write<Position>(dirty).x = 3;

    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    ashiato::write_persistent_snapshot(stream, source.create_snapshot(), serialization);
    ashiato::Registry schema;
    serialization.register_component<Position>(schema, "Position");
    ashiato::Registry replay;
    serialization.register_component<Position>(replay, "Position");
    replay.restore_snapshot(ashiato::read_persistent_snapshot(stream, schema, serialization));

    REQUIRE_FALSE(replay.is_dirty<Position>(clean));
    REQUIRE(replay.is_dirty<Position>(dirty));
}

TEST_CASE("persistent delta snapshots handle values and tombstones separately from serialization") {
    ashiato::ComponentSerializationRegistry serialization;
    ashiato::Registry source;
    serialization.register_component<Position, CountingPositionTraits>(source, "Position");
    serialization.register_component<Velocity>(source, "Velocity");
    source.register_component<Active>("Active");

    const ashiato::Entity updated = source.create();
    const ashiato::Entity removed = source.create();
    const ashiato::Entity destroyed = source.create();
    REQUIRE(source.add<Position>(updated, Position{1, 1}) != nullptr);
    REQUIRE(source.add<Position>(removed, Position{2, 2}) != nullptr);
    REQUIRE(source.add<Velocity>(removed, Velocity{3.0f, 4.0f}) != nullptr);
    REQUIRE(source.add<Position>(destroyed, Position{5, 5}) != nullptr);
    REQUIRE(source.add<Active>(destroyed));
    source.clear_all_dirty<Position>();
    source.clear_all_dirty<Velocity>();
    source.clear_all_dirty<Active>();

    auto baseline = source.create_snapshot();
    ashiato::Registry replay;
    serialization.register_component<Position, CountingPositionTraits>(replay, "Position");
    serialization.register_component<Velocity>(replay, "Velocity");
    replay.register_component<Active>("Active");
    replay.restore_snapshot(baseline);

    source.write<Position>(updated).x = 10;
    REQUIRE(source.remove<Velocity>(removed));
    REQUIRE(source.destroy(destroyed));

    CountingPositionTraits::serialize_calls = 0;
    CountingPositionTraits::deserialize_calls = 0;
    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    ashiato::write_persistent_delta_snapshot(stream, source.create_delta_snapshot(baseline), baseline, serialization);

    ashiato::Registry::DeltaSnapshot loaded = ashiato::read_persistent_delta_snapshot(stream, replay, baseline, serialization);
    replay.restore_delta_snapshot(loaded);

    REQUIRE(replay.get<Position>(updated).x == 10);
    REQUIRE(replay.get<Position>(updated).y == 1);
    REQUIRE_FALSE(replay.contains<Velocity>(removed));
    REQUIRE_FALSE(replay.alive(destroyed));
    REQUIRE(CountingPositionTraits::serialize_calls == 1);
    REQUIRE(CountingPositionTraits::deserialize_calls == 1);
}

TEST_CASE("persistent snapshot serialization pass aligned quantized values to traits") {
    ashiato::ComponentSerializationRegistry serialization;
    ashiato::Registry source;
    serialization.register_component<OverAlignedPersistentComponent, OverAlignedPersistentTraits>(source, "OverAligned");

    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<OverAlignedPersistentComponent>(entity, OverAlignedPersistentComponent{7}) != nullptr);

    OverAlignedPersistentTraits::all_aligned = true;
    std::stringstream full_stream(std::ios::in | std::ios::out | std::ios::binary);
    ashiato::write_persistent_snapshot(full_stream, source.create_snapshot(), serialization);

    ashiato::Registry schema;
    serialization.register_component<OverAlignedPersistentComponent, OverAlignedPersistentTraits>(schema, "OverAligned");
    ashiato::Registry::Snapshot loaded = ashiato::read_persistent_snapshot(full_stream, schema, serialization);
    ashiato::Registry restored;
    restored.restore_snapshot(loaded);

    REQUIRE(restored.get<OverAlignedPersistentComponent>(entity).value == 7);
    REQUIRE(OverAlignedPersistentTraits::all_aligned);

    source.clear_all_dirty<OverAlignedPersistentComponent>();
    const auto baseline = source.create_snapshot();
    source.write<OverAlignedPersistentComponent>(entity).value = 11;

    OverAlignedPersistentTraits::all_aligned = true;
    std::stringstream delta_stream(std::ios::in | std::ios::out | std::ios::binary);
    ashiato::write_persistent_delta_snapshot(delta_stream, source.create_delta_snapshot(baseline), baseline, serialization);
    ashiato::Registry::DeltaSnapshot delta = ashiato::read_persistent_delta_snapshot(delta_stream, restored, baseline, serialization);
    restored.restore_delta_snapshot(delta);

    REQUIRE(restored.get<OverAlignedPersistentComponent>(entity).value == 11);
    REQUIRE(OverAlignedPersistentTraits::all_aligned);
}

TEST_CASE("persistent delta tombstones do not call component serialization") {
    ashiato::ComponentSerializationRegistry serialization;
    ashiato::Registry source;
    serialization.register_component<Position, CountingPositionTraits>(source, "Position");

    const ashiato::Entity removed = source.create();
    REQUIRE(source.add<Position>(removed, Position{2, 2}) != nullptr);
    source.clear_all_dirty<Position>();
    auto baseline = source.create_snapshot();
    REQUIRE(source.remove<Position>(removed));

    CountingPositionTraits::serialize_calls = 0;
    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    ashiato::write_persistent_delta_snapshot(stream, source.create_delta_snapshot(baseline), baseline, serialization);

    REQUIRE(CountingPositionTraits::serialize_calls == 0);
}

TEST_CASE("persistent snapshots reject missing serialization and duplicate component names") {
    ashiato::Registry registry;
    registry.register_component<Position>("Position");
    REQUIRE_THROWS_AS(registry.register_component<Velocity>("Position"), std::logic_error);

    const ashiato::Entity entity = registry.create();
    REQUIRE(registry.add<Position>(entity, Position{1, 2}) != nullptr);

    ashiato::ComponentSerializationRegistry serialization;
    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    REQUIRE_THROWS_AS(ashiato::write_persistent_snapshot(stream, registry.create_snapshot(), serialization), std::logic_error);
}

TEST_CASE("persistent snapshot frame bit length supports skipping frames") {
    ashiato::ComponentSerializationRegistry serialization;
    ashiato::Registry source;
    serialization.register_component<Position, CountingPositionTraits>(source, "Position");
    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<Position>(entity, Position{1, 1}) != nullptr);

    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    ashiato::write_persistent_snapshot(stream, source.create_snapshot(), serialization);
    source.write<Position>(entity).x = 9;
    ashiato::write_persistent_snapshot(stream, source.create_snapshot(), serialization);

    const std::string bytes = stream.str();
    REQUIRE(bytes.size() >= 20U);
    auto read_u64 = [&](std::size_t offset) {
        std::uint64_t value = 0;
        for (std::size_t index = 0; index < 8U; ++index) {
            value |= static_cast<std::uint64_t>(static_cast<unsigned char>(bytes[offset + index])) << (index * 8U);
        }
        return value;
    };
    const std::uint64_t first_bits = read_u64(12U);
    const std::size_t second_offset = 20U + static_cast<std::size_t>((first_bits + 7U) / 8U);
    REQUIRE(second_offset < bytes.size());

    std::stringstream second(bytes.substr(second_offset), std::ios::in | std::ios::out | std::ios::binary);
    ashiato::Registry::Snapshot loaded = ashiato::read_persistent_snapshot(second, source, serialization);
    ashiato::Registry restored;
    restored.restore_snapshot(loaded);
    REQUIRE(restored.get<Position>(entity).x == 9);
}

TEST_CASE("persistent snapshot read rejects unread serialization payload bits") {
    ashiato::ComponentSerializationRegistry writer_serialization;
    ashiato::Registry source;
    writer_serialization.register_component<Position, CountingPositionTraits>(source, "Position");
    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<Position>(entity, Position{1, 2}) != nullptr);

    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    ashiato::write_persistent_snapshot(stream, source.create_snapshot(), writer_serialization);

    ashiato::ComponentSerializationRegistry reader_serialization;
    ashiato::Registry schema;
    reader_serialization.register_component<Position, UnreadPositionTraits>(schema, "Position");

    REQUIRE_THROWS_AS(ashiato::read_persistent_snapshot(stream, schema, reader_serialization), std::runtime_error);
}

TEST_CASE("persistent snapshot reads reject truncated frames") {
    ashiato::ComponentSerializationRegistry serialization;
    ashiato::Registry source;
    serialization.register_component<Position, CountingPositionTraits>(source, "Position");

    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<Position>(entity, Position{3, 4}) != nullptr);

    std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
    ashiato::write_persistent_snapshot(stream, source.create_snapshot(), serialization);
    std::string bytes = stream.str();
    REQUIRE(bytes.size() > 8U);
    bytes.pop_back();

    ashiato::Registry schema;
    serialization.register_component<Position, CountingPositionTraits>(schema, "Position");
    std::stringstream truncated(bytes, std::ios::in | std::ios::out | std::ios::binary);
    REQUIRE_THROWS_AS(ashiato::read_persistent_snapshot(truncated, schema, serialization), std::runtime_error);
}

TEST_CASE("delta snapshots restore dirty values additions removals and destroyed entities") {
    ashiato::Registry source;
    source.register_component<Position>("Position");
    source.register_component<Velocity>("Velocity");
    source.register_component<Health>("Health");
    source.declare_owned_group<Position, Velocity>();

    const ashiato::Entity updated = source.create();
    const ashiato::Entity removed_component = source.create();
    const ashiato::Entity destroyed = source.create();
    REQUIRE(source.add<Position>(updated, Position{1, 1}) != nullptr);
    REQUIRE(source.add<Velocity>(updated, Velocity{1.0f, 1.0f}) != nullptr);
    REQUIRE(source.add<Position>(removed_component, Position{2, 2}) != nullptr);
    REQUIRE(source.add<Velocity>(removed_component, Velocity{2.0f, 2.0f}) != nullptr);
    REQUIRE(source.add<Position>(destroyed, Position{3, 3}) != nullptr);
    REQUIRE(source.add<Health>(destroyed, Health{30}) != nullptr);
    source.clear_all_dirty<Position>();
    source.clear_all_dirty<Velocity>();
    source.clear_all_dirty<Health>();

    auto baseline = source.create_snapshot();
    ashiato::Registry replay;
    replay.register_component<Position>("Position");
    replay.register_component<Velocity>("Velocity");
    replay.register_component<Health>("Health");
    replay.declare_owned_group<Position, Velocity>();
    replay.restore_snapshot(baseline);

    source.write<Position>(updated).x = 10;
    const ashiato::Entity added = source.create();
    REQUIRE(source.add<Position>(added, Position{4, 4}) != nullptr);
    REQUIRE(source.add<Velocity>(added, Velocity{4.0f, 4.0f}) != nullptr);
    REQUIRE(source.remove<Velocity>(removed_component));
    REQUIRE(source.destroy(destroyed));

    auto delta = source.create_delta_snapshot(baseline);
    replay.restore_delta_snapshot(delta);

    REQUIRE(replay.alive(updated));
    REQUIRE(replay.get<Position>(updated).x == 10);
    REQUIRE(replay.get<Position>(updated).y == 1);
    REQUIRE(replay.get<Velocity>(updated).dx == 1.0f);
    REQUIRE(replay.alive(added));
    REQUIRE(replay.get<Position>(added).x == 4);
    REQUIRE(replay.get<Velocity>(added).dx == 4.0f);
    REQUIRE(replay.alive(removed_component));
    REQUIRE(replay.get<Position>(removed_component).x == 2);
    REQUIRE_FALSE(replay.contains<Velocity>(removed_component));
    REQUIRE_FALSE(replay.alive(destroyed));
    REQUIRE_FALSE(replay.contains<Position>(destroyed));
    REQUIRE_FALSE(replay.contains<Health>(destroyed));
    REQUIRE(replay.is_dirty<Position>(updated));
    REQUIRE(replay.is_dirty<Position>(added));
    REQUIRE(replay.is_dirty<Velocity>(removed_component));

    std::vector<ashiato::Entity> grouped;
    replay.view<Position, Velocity>().each([&](ashiato::Entity entity, Position&, Velocity&) {
        grouped.push_back(entity);
    });
    REQUIRE(std::find(grouped.begin(), grouped.end(), updated) != grouped.end());
    REQUIRE(std::find(grouped.begin(), grouped.end(), added) != grouped.end());
    REQUIRE(std::find(grouped.begin(), grouped.end(), removed_component) == grouped.end());
}

TEST_CASE("delta snapshots restore tag additions and removals") {
    ashiato::Registry source;
    source.register_component<Position>("Position");
    source.register_component<Active>("Active");

    const ashiato::Entity kept = source.create();
    const ashiato::Entity removed = source.create();
    REQUIRE(source.add<Position>(kept, Position{1, 0}) != nullptr);
    REQUIRE(source.add<Position>(removed, Position{2, 0}) != nullptr);
    REQUIRE(source.add<Active>(removed));
    source.clear_all_dirty<Active>();
    source.clear_all_dirty<Position>();

    auto baseline = source.create_snapshot();
    ashiato::Registry replay;
    replay.register_component<Position>("Position");
    replay.register_component<Active>("Active");
    replay.restore_snapshot(baseline);

    REQUIRE(source.add<Active>(kept));
    REQUIRE(source.remove<Active>(removed));

    auto delta = source.create_delta_snapshot(baseline);
    replay.restore_delta_snapshot(delta);

    REQUIRE(replay.has<Active>(kept));
    REQUIRE_FALSE(replay.has<Active>(removed));
    REQUIRE(replay.is_dirty<Active>(kept));
    REQUIRE(replay.is_dirty<Active>(removed));

    std::vector<ashiato::Entity> active_entities;
    replay.view<const Position>().with_tags<const Active>().each([&](ashiato::Entity entity, const Position&) {
        active_entities.push_back(entity);
    });
    REQUIRE(active_entities == std::vector<ashiato::Entity>{kept});
}

TEST_CASE("delta snapshots restore singleton dirty values") {
    ashiato::Registry source;
    source.register_component<GameTime>("GameTime");
    source.clear_all_dirty<GameTime>();

    auto baseline = source.create_snapshot();
    ashiato::Registry replay;
    replay.register_component<GameTime>("GameTime");
    replay.restore_snapshot(baseline);

    source.write<GameTime>().tick = 55;
    auto delta = source.create_delta_snapshot(baseline);
    replay.restore_delta_snapshot(delta);

    REQUIRE(replay.get<GameTime>().tick == 55);
    REQUIRE(replay.is_dirty<GameTime>());
}

TEST_CASE("delta snapshots exclude system-tagged job bookkeeping entities") {
    ashiato::Registry source;
    source.register_component<Position>("Position");

    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<Position>(entity, Position{1, 0}) != nullptr);

    const ashiato::Entity job = source.job<Position>(0).each([](ashiato::Entity, Position&) {});
    REQUIRE(source.add<Position>(job, Position{99, 0}) != nullptr);
    source.clear_all_dirty<Position>();

    auto baseline = source.create_snapshot();
    ashiato::Registry replay;
    replay.register_component<Position>("Position");
    replay.restore_snapshot(baseline);

    source.write<Position>(entity).x = 5;
    source.write<Position>(job).x = 100;

    auto delta = source.create_delta_snapshot(baseline);
    replay.restore_delta_snapshot(delta);

    REQUIRE(replay.get<Position>(entity).x == 5);
    REQUIRE_FALSE(replay.alive(job));
    REQUIRE_FALSE(replay.contains<Position>(job));
}

TEST_CASE("delta restore validates baseline token and component metadata") {
    ashiato::Registry source;
    source.register_component<Position>("Position");
    source.register_component<Velocity>("Velocity");
    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<Position>(entity, Position{1, 1}) != nullptr);
    REQUIRE(source.add<Velocity>(entity, Velocity{1.0f, 1.0f}) != nullptr);
    source.clear_all_dirty<Position>();
    source.clear_all_dirty<Velocity>();

    auto baseline = source.create_snapshot();
    source.write<Position>(entity).x = 2;
    REQUIRE(source.remove<Velocity>(entity));
    auto delta = source.create_delta_snapshot(baseline);

    ashiato::Registry wrong_baseline;
    wrong_baseline.register_component<Position>("Position");
    wrong_baseline.register_component<Velocity>("Velocity");
    REQUIRE_THROWS_AS(wrong_baseline.restore_delta_snapshot(delta), std::logic_error);

    ashiato::Registry missing_component;
    missing_component.register_component<Position>("Position");
    missing_component.restore_snapshot(baseline);
    REQUIRE(missing_component.destroy(missing_component.component<Velocity>()));
    REQUIRE_THROWS_AS(missing_component.restore_delta_snapshot(delta), std::logic_error);

    // A removal of a value the registry already lacks is applied as a no-op: the same delta has it for a component
    // added and removed since the baseline, which the registry never had.
    ashiato::Registry missing_removed_value;
    missing_removed_value.register_component<Position>("Position");
    missing_removed_value.register_component<Velocity>("Velocity");
    missing_removed_value.restore_snapshot(baseline);
    REQUIRE(missing_removed_value.remove<Velocity>(entity));
    missing_removed_value.restore_delta_snapshot(delta);
    REQUIRE(missing_removed_value.get<Position>(entity).x == 2);
    REQUIRE_FALSE(missing_removed_value.contains<Velocity>(entity));
}

TEST_CASE("delta snapshots reject dirty move-only non-trivial component storage") {
    ashiato::Registry source;
    source.register_component<std::unique_ptr<int>>("OwnedInt");
    auto baseline = source.create_snapshot();

    const ashiato::Entity entity = source.create();
    REQUIRE(source.add<std::unique_ptr<int>>(entity, new int(1)) != nullptr);

    REQUIRE_THROWS_AS(source.create_delta_snapshot(baseline), std::logic_error);
}
