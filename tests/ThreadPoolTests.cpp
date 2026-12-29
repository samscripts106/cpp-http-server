
#include <gtest/gtest.h>
#include "concurrency/ThreadPool.hpp"

#include <atomic>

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

