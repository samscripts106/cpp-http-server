#pragma once 

#include <vector>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <cstddef>
#include "concurrency/MoveOnlyTask.hpp"

class ThreadPool {
public:
    explicit ThreadPool (std::size_t thread_count, std::size_t max_queue_size = 100);
    ~ThreadPool();

    // A ThreadPool must not be copied or moved.
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;
    ThreadPool(ThreadPool&&) = delete;
    ThreadPool& operator=(ThreadPool&&) = delete;

    // Add a task to the shared queue
    bool enqueue(MoveOnlyTask&& task); // true if the task was successfully added & false if the queue is full or shutting down

private:
    std::vector <std::thread> workers; //stores the worker threads
    std::queue<MoveOnlyTask> tasks; //shared queue of pending tasks

    std::mutex queue_mutex; //protects the queue from concurrent access
    std::condition_variable condition; //wakes workers when tasks become available 

    std::size_t max_queue_size;
    bool stopping = false; //signals wokers to shutdown

    // Function executed independently by every worker
    void workerLoop();
};