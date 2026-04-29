#pragma once

#include <string>

namespace evolution::sim_api {

enum class ResultCode {
    Ok,
    NotFound,
    Rejected,
    Unsupported,
};

struct CommandResult {
    ResultCode code{ResultCode::Ok};
    std::string message{};

    [[nodiscard]] bool ok() const noexcept { return code == ResultCode::Ok; }
};

}  // namespace evolution::sim_api
