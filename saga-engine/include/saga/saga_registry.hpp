#pragma once
// ====================================================================================
// Saga Registry — Stores and manages registered Saga definitions
// ====================================================================================

#include <string>
#include <unordered_map>
#include <optional>
#include <vector>
#include <saga/saga_definition.hpp>
#include <common/pg_client.hpp>

namespace dopp::saga {

class SagaRegistry {
public:
    explicit SagaRegistry(dopp::common::PgClient& db);

    void register_saga(const SagaDefinition& definition);
    std::optional<SagaDefinition> get_definition(const std::string& name, int version = 1) const;
    std::vector<SagaDefinition> list_definitions() const;

private:
    dopp::common::PgClient& db_;
    std::unordered_map<std::string, SagaDefinition> definitions_;

    std::string make_key(const std::string& name, int version) const {
        return name + ":v" + std::to_string(version);
    }
};

} // namespace dopp::saga
