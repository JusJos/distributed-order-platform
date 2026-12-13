// ====================================================================================
// Saga Registry — Implementation
// ====================================================================================

#include <saga/saga_registry.hpp>
#include <spdlog/spdlog.h>

namespace dopp::saga {

SagaRegistry::SagaRegistry(dopp::common::PgClient& db) : db_(db) {}

void SagaRegistry::register_saga(const SagaDefinition& definition) {
    std::string key = make_key(definition.get_name(), definition.get_version());
    definitions_[key] = definition;

    try {
        db_.execute(
            "INSERT INTO saga.saga_definitions (saga_name, version, description, timeout_seconds) "
            "VALUES ($1, $2, $3, $4) ON CONFLICT (saga_name, version) DO UPDATE SET "
            "timeout_seconds = EXCLUDED.timeout_seconds",
            definition.get_name(),
            definition.get_version(),
            "Registered saga definition",
            static_cast<int>(definition.get_timeout().count())
        );
        spdlog::info("Registered Saga Definition '{}' (v{})", definition.get_name(), definition.get_version());
    } catch (const std::exception& e) {
        spdlog::warn("Failed to persist saga definition in PostgreSQL: {}", e.what());
    }
}

std::optional<SagaDefinition> SagaRegistry::get_definition(const std::string& name, int version) const {
    std::string key = make_key(name, version);
    auto it = definitions_.find(key);
    if (it != definitions_.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::vector<SagaDefinition> SagaRegistry::list_definitions() const {
    std::vector<SagaDefinition> list;
    for (const auto& [k, def] : definitions_) {
        list.push_back(def);
    }
    return list;
}

} // namespace dopp::saga
