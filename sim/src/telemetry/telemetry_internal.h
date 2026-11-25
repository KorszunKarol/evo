#pragma once

// Private to sim/src/telemetry: the SQLite plumbing and TelemetrySystem::Impl shared by the
// telemetry translation units.

#include "evolution/sim/telemetry_system.h"
#include "evolution/sim/environment/plant_genetics.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/disease.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"
#include <algorithm>
#include <chrono>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <numeric>
#include <optional>
#include <variant>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <sqlite3.h>
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

namespace telemetry_internal {

using Json = nlohmann::json;

[[nodiscard]] inline std::string SqliteMessage(sqlite3 *db) {
  return db != nullptr ? sqlite3_errmsg(db) : "sqlite database is not open";
}

[[nodiscard]] inline int BoolInt(bool value) noexcept { return value ? 1 : 0; }

[[nodiscard]] inline std::uint32_t EntityId(entt::entity entity) noexcept {
  return entity == entt::null ? 0U : static_cast<std::uint32_t>(entity);
}

[[nodiscard]] inline double Sq(double value) noexcept { return value * value; }

inline void BindText(sqlite3_stmt *stmt, int index, std::string_view value) {
  sqlite3_bind_text(stmt, index, value.data(), static_cast<int>(value.size()),
                    SQLITE_TRANSIENT);
}

[[nodiscard]] inline double StoreableReal(double value) noexcept {
  const auto bits = std::bit_cast<std::uint64_t>(value);
  const auto exponent = bits & 0x7FF0000000000000ULL;
  if (exponent != 0x7FF0000000000000ULL) {
    return value;
  }

  const auto mantissa = bits & 0x000FFFFFFFFFFFFFULL;
  if (mantissa != 0ULL) {
    return 0.0;
  }

  const bool negative = (bits & 0x8000000000000000ULL) != 0ULL;
  return negative ? -std::numeric_limits<double>::max()
                  : std::numeric_limits<double>::max();
}

inline void BindReal(sqlite3_stmt *stmt, int index, double value) {
  sqlite3_bind_double(stmt, index, StoreableReal(value));
}

inline void StepAndReset(sqlite3 *db, sqlite3_stmt *stmt, std::string_view operation) {
  const int rc = sqlite3_step(stmt);
  if (rc != SQLITE_DONE) {
    std::string message =
        std::string(operation) + " failed: " + SqliteMessage(db);
    sqlite3_reset(stmt);
    sqlite3_clear_bindings(stmt);
    throw std::runtime_error(message);
  }
  sqlite3_reset(stmt);
  sqlite3_clear_bindings(stmt);
}

class Statement {
public:
  Statement() = default;
  Statement(sqlite3 *db, const char *sql) { prepare(db, sql); }
  ~Statement() { finalize(); }

  Statement(const Statement &) = delete;
  Statement &operator=(const Statement &) = delete;

  Statement(Statement &&other) noexcept
      : db_(std::exchange(other.db_, nullptr)),
        stmt_(std::exchange(other.stmt_, nullptr)) {}

  Statement &operator=(Statement &&other) noexcept {
    if (this != &other) {
      finalize();
      db_ = std::exchange(other.db_, nullptr);
      stmt_ = std::exchange(other.stmt_, nullptr);
    }
    return *this;
  }

  void prepare(sqlite3 *db, const char *sql) {
    finalize();
    db_ = db;
    const int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt_, nullptr);
    if (rc != SQLITE_OK) {
      throw std::runtime_error("sqlite prepare failed: " + SqliteMessage(db_));
    }
  }

  [[nodiscard]] sqlite3_stmt *get() noexcept { return stmt_; }

  void step(std::string_view operation) { StepAndReset(db_, stmt_, operation); }

private:
  void finalize() noexcept {
    if (stmt_ != nullptr) {
      sqlite3_finalize(stmt_);
      stmt_ = nullptr;
    }
  }

  sqlite3 *db_{nullptr};
  sqlite3_stmt *stmt_{nullptr};
};

}  // namespace telemetry_internal

using namespace telemetry_internal;

struct TelemetrySystem::Impl {
  sqlite3 *db{nullptr};
  bool transaction_open{false};
  std::atomic<std::uint64_t> buffered_writes{0};
  std::uint64_t write_batch_limit{10000};
  std::mutex db_mutex;
  std::mutex queue_mutex;
  std::condition_variable queue_cv;
  std::deque<std::function<void(Impl&)>> queue;
  std::jthread writer_thread;
  bool stopping{false};
  std::size_t active_writes{0};
  std::atomic<std::uint64_t> enqueued_tasks{0};
  std::atomic<std::uint64_t> completed_tasks{0};
  std::atomic<std::uint64_t> dropped_tasks{0};
  std::atomic<std::uint64_t> queue_depth_max{0};
  std::atomic<std::uint64_t> enqueue_wait_ns{0};
  std::atomic<std::uint64_t> writer_busy_ns{0};
  std::atomic<std::uint64_t> writer_errors{0};
  std::mutex writer_error_mutex;
  std::string last_writer_error{};

  Statement insert_run;
  Statement insert_tick;
  Statement insert_frame_timing;
  Statement insert_energy_accounting;
  Statement insert_disease_summary;
  Statement insert_system_timing;
  Statement insert_system_job_metric;
  Statement insert_kernel_metric;
  Statement insert_runtime_metrics;
  Statement insert_event;
  Statement insert_snapshot;
  Statement insert_brain_trace;
  Statement insert_brain_prediction;
  Statement insert_brain_option;
  Statement insert_patch_memory;
  Statement insert_funnel;
  Statement insert_memory_grid;
  Statement insert_plant_patch;
  Statement insert_patch_snapshot;
  Statement insert_patch_event;
  Statement insert_anomaly;

  ~Impl() {
    try {
      stop_writer();
      commit();
    } catch (...) {
    }
    if (db != nullptr) {
      // Statement members finalize after this destructor body. Defer closing
      // the connection until the last statement is gone; close() returns BUSY
      // here and would leak the connection instead.
      sqlite3_close_v2(db);
      db = nullptr;
    }
  }

  void exec(const char *sql) {
    char *err = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
      std::string message = err != nullptr ? err : SqliteMessage(db);
      sqlite3_free(err);
      throw std::runtime_error(message);
    }
  }

  void try_exec(const char *sql) noexcept {
    char *err = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK && err != nullptr) {
      sqlite3_free(err);
      return;
    }
    sqlite3_free(err);
  }

  // Defined in telemetry_schema.cpp: creates and migrates the schema, then starts the writer.
  void open(const std::filesystem::path &path);

  // Called with db_mutex held by the writer. Payloads are owned by the task.
  void write_event(std::uint64_t tick, double sim_time, std::string_view type,
                   std::uint32_t entity_id, std::uint32_t related_entity_id,
                   genetics::GenomeId genome_id, SpeciesId species_id,
                   std::string_view severity, const std::string& payload_json) {
    auto *stmt = insert_event.get();
    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(tick));
    BindReal(stmt, 2, sim_time);
    BindText(stmt, 3, type);
    sqlite3_bind_int64(stmt, 4, static_cast<sqlite3_int64>(entity_id));
    sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(related_entity_id));
    sqlite3_bind_int64(stmt, 6, static_cast<sqlite3_int64>(genome_id));
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(species_id));
    BindText(stmt, 8, severity);
    BindText(stmt, 9, payload_json);
    insert_event.step("insert event");
    ++buffered_writes;
  }

  void start_writer() {
    writer_thread = std::jthread([this](std::stop_token token) {
      while (!token.stop_requested()) {
        std::function<void(Impl&)> task;
        {
          std::unique_lock lock(queue_mutex);
          queue_cv.wait(lock, [&] { return stopping || token.stop_requested() || !queue.empty(); });
          if ((stopping || token.stop_requested()) && queue.empty()) {
            break;
          }
          task = std::move(queue.front());
          queue.pop_front();
          ++active_writes;
        }
        try {
          const auto write_start = std::chrono::steady_clock::now();
          std::lock_guard db_lock(db_mutex);
          task(*this);
          if (buffered_writes >= write_batch_limit) {
            commit_and_restart();
          }
          const auto write_end = std::chrono::steady_clock::now();
          writer_busy_ns.fetch_add(static_cast<std::uint64_t>(
              std::chrono::duration_cast<std::chrono::nanoseconds>(write_end - write_start).count()),
              std::memory_order_relaxed);
          completed_tasks.fetch_add(1, std::memory_order_relaxed);
        } catch (const std::exception& e) {
          {
            std::lock_guard error_lock(writer_error_mutex);
            last_writer_error = e.what();
          }
          ++writer_errors;
        } catch (...) {
          {
            std::lock_guard error_lock(writer_error_mutex);
            last_writer_error = "unknown telemetry writer error";
          }
          ++writer_errors;
        }
        {
          std::lock_guard lock(queue_mutex);
          --active_writes;
        }
        queue_cv.notify_all();
      }
    });
  }

  [[nodiscard]] bool enqueue(std::function<void(Impl&)> task,
                             std::size_t max_buffered_tasks) {
    const auto wait_start = std::chrono::steady_clock::now();
    {
      std::lock_guard lock(queue_mutex);
      const auto wait_end = std::chrono::steady_clock::now();
      enqueue_wait_ns.fetch_add(static_cast<std::uint64_t>(
          std::chrono::duration_cast<std::chrono::nanoseconds>(wait_end - wait_start).count()),
          std::memory_order_relaxed);
      if (queue.size() + active_writes >= max_buffered_tasks) {
        dropped_tasks.fetch_add(1, std::memory_order_relaxed);
        return false;
      }
      queue.push_back(std::move(task));
      enqueued_tasks.fetch_add(1, std::memory_order_relaxed);
      std::uint64_t observed = queue_depth_max.load(std::memory_order_relaxed);
      const auto depth = static_cast<std::uint64_t>(queue.size());
      while (observed < depth &&
             !queue_depth_max.compare_exchange_weak(observed, depth,
                                                     std::memory_order_relaxed)) {}
    }
    queue_cv.notify_one();
    return true;
  }

  void drain_queue() {
    std::unique_lock lock(queue_mutex);
    queue_cv.wait(lock, [&] { return queue.empty() && active_writes == 0; });
  }

  void stop_writer() {
    if (!writer_thread.joinable()) {
      return;
    }
    drain_queue();
    {
      std::lock_guard lock(queue_mutex);
      stopping = true;
    }
    queue_cv.notify_all();
    writer_thread.request_stop();
    writer_thread.join();
  }

  // Defined in telemetry_schema.cpp.
  void prepare_statements();

  void begin() {
    if (!transaction_open) {
      exec("BEGIN IMMEDIATE;");
      transaction_open = true;
    }
  }

  void commit() {
    if (transaction_open) {
      exec("COMMIT;");
      transaction_open = false;
      buffered_writes = 0;
    }
  }

  void commit_and_restart() {
    commit();
    begin();
  }

  [[nodiscard]] std::string consume_writer_error() {
    if (writer_errors.exchange(0) == 0) {
      return {};
    }
    std::lock_guard lock(writer_error_mutex);
    return last_writer_error;
  }
};

}  // namespace evolution::sim
