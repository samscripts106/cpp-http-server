#pragma once

#include <memory>
#include <utility>
#include <type_traits>

// Base class providing a common interface for all stored callables.
class TaskBase {
public:
    virtual ~TaskBase() = default;

    virtual void execute() = 0;
};

// Stores a specific callable type.
template <typename Func>
class TaskHolder : public TaskBase {
public:
    template <typename F>
    explicit TaskHolder(F&& func)
        : func_(std::forward<F>(func)) {}

    void execute() override {
        func_();
    }

private:
    Func func_;
};

class MoveOnlyTask {
public:
    MoveOnlyTask() = default;
    // Check whether the wrapper contains a callable.
    explicit operator bool() const noexcept {
        return static_cast<bool>(task_);
    }
    // Allow construction from any callable type.
    template <typename Func>
    MoveOnlyTask(Func&& func)
        : task_(std::make_unique<TaskHolder<std::decay_t<Func>>>(
              std::forward<Func>(func))) {}

    // Allow ownership transfer, but prevent copying.
    MoveOnlyTask(MoveOnlyTask&&) noexcept = default;
    MoveOnlyTask& operator=(MoveOnlyTask&&) noexcept = default;

    MoveOnlyTask(const MoveOnlyTask&) = delete;
    MoveOnlyTask& operator=(const MoveOnlyTask&) = delete;

    // Execute the stored callable.
    void operator()() {
        task_->execute();
    }

private:
    std::unique_ptr<TaskBase> task_;
};