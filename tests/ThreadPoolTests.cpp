#include <gtest/gtest.h>
#include "concurrency/ThreadPool.hpp"
#include <future>
#include <atomic>
#include <memory>
#include <vector>
#include <thread>

// Test 1: Verify that a submitted task gets executed
TEST(ThreadPoolTests, ExecutesSingleTask) {
    std::atomic<bool> executed = false;

    {
        ThreadPool pool(2);

        pool.enqueue([&executed]() {
            executed = true;
        });
    }

    // Destructor waits for queued tasks to finish
    EXPECT_TRUE(executed);
}

// Test 2: Verify that multiple submitted tasks get executed
TEST(ThreadPoolTests, ExecutesMultipleTasks) {
    std::atomic<int> completed = 0;

    {
        ThreadPool pool(3);

        for (int i = 0; i < 10; i++) {
            pool.enqueue([&completed]() {
                completed++;
            });
        }
    }

    EXPECT_EQ(completed, 10);
}

// Test 3: Verify that queued tasks finish during shutdown
TEST(ThreadPoolTests, CompletesQueuedTasksBeforeShutdown) {
    std::atomic<int> completed = 0;

    {
        ThreadPool pool(2);

        for (int i = 0; i < 20; i++) {
            pool.enqueue([&completed]() {
                completed++;
            });
        }
    }

    EXPECT_EQ(completed, 20);
}

// Test 4: Verify that creating a zero-thread pool throws an exception
TEST(ThreadPoolTests, RejectsZeroThreads) {
    EXPECT_THROW(ThreadPool pool(0), std::invalid_argument);
}


// Test 5: Verify that a worker continues after a task throws an exception
TEST(ThreadPoolTests, ContinuesProcessingAfterTaskException) {
    std::atomic<int> completed = 0;

    {
        ThreadPool pool(1);

        pool.enqueue([]() {
            throw std::runtime_error("Test exception");
        });

        pool.enqueue([&completed]() {
            completed++;
        });
    }

    EXPECT_EQ(completed, 1);
}


// Test 6: Verify that a zero-capacity queue is rejected
TEST(ThreadPoolTests, RejectsZeroQueueCapacity) {
    EXPECT_THROW(ThreadPool pool(2, 0), std::invalid_argument);
}


// Test 7: Verify that tasks are rejected when the queue is full
TEST(ThreadPoolTests, RejectsTasksWhenQueueIsFull) {

    // Declare synchronization objects before the pool so they outlive it
    std::promise<void> task_started;
    std::promise<void> release_task;

    std::future<void> started_signal = task_started.get_future();

    std::shared_future<void> release_signal =
        release_task.get_future().share();

    ThreadPool pool(1, 1);

    // Occupy the only worker
    bool first_accepted = pool.enqueue([&]() {
        task_started.set_value();
        release_signal.wait();
    });

    ASSERT_TRUE(first_accepted);

    // Wait until the worker starts executing the first task
    started_signal.wait();

    // The only queue slot is now available
    bool second_accepted = pool.enqueue([]() {});

    // The queue is full, so this task must be rejected
    bool third_accepted = pool.enqueue([]() {});

    EXPECT_TRUE(second_accepted);
    EXPECT_FALSE(third_accepted);

    // Release the worker before the pool is destroyed
    release_task.set_value();
}

// Test 8: Verify that the thread pool executes tasks capturing unique_ptr
TEST(ThreadPoolTests, ExecutesMoveOnlyTask) {
    std::atomic<int> result = 0;

    {
        ThreadPool pool(1);

        auto value = std::make_unique<int>(42);

        MoveOnlyTask task([value = std::move(value), &result]() {
            result = *value;
        });

        EXPECT_FALSE(value);
        EXPECT_TRUE(pool.enqueue(std::move(task)));
    }

    EXPECT_EQ(result, 42);
}


// Test 9: Verify that a rejected move-only task retains ownership
TEST(ThreadPoolTests, PreservesRejectedMoveOnlyTask) {
    std::promise<void> task_started;
    std::promise<void> release_task;

    std::future<void> started_signal = task_started.get_future();

    std::shared_future<void> release_signal =
        release_task.get_future().share();

    std::atomic<int> result = 0;

    {
        ThreadPool pool(1, 1);

        // Occupy the only worker.
        EXPECT_TRUE(pool.enqueue([&]() {
            task_started.set_value();
            release_signal.wait();
        }));

        started_signal.wait();

        // Fill the queue's only available slot.
        EXPECT_TRUE(pool.enqueue([]() {}));

        auto value = std::make_unique<int>(42);

        MoveOnlyTask task([value = std::move(value), &result]() {
            result = *value;
        });

        // Queue is full, so the task should be rejected.
        EXPECT_FALSE(pool.enqueue(std::move(task)));

        // The rejected task should still own its callable.
        EXPECT_TRUE(task);

        // Execute it manually to verify ownership was preserved.
        task();

        EXPECT_EQ(result, 42);

        release_task.set_value();
    }
}

// Test 10: Verify that multiple producer threads can enqueue tasks concurrently
TEST(ThreadPoolTests, HandlesConcurrentEnqueueing) {
    constexpr int producer_count = 5;
    constexpr int tasks_per_producer = 20;

    std::atomic<int> completed = 0;

    {
        ThreadPool pool(4, 200);

        std::vector<std::thread> producers;

        for (int i = 0; i < producer_count; i++) {
            producers.emplace_back([&]() {
                for (int j = 0; j < tasks_per_producer; j++) {
                    bool accepted = pool.enqueue([&]() {
                        completed++;
                    });

                    EXPECT_TRUE(accepted);
                }
            });
        }

        // Wait for all producer threads to finish submitting tasks.
        for (auto& producer : producers) {
            producer.join();
        }
    }

    EXPECT_EQ(completed, producer_count * tasks_per_producer);
}