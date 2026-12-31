#include "concurrency/ThreadPool.hpp"
#include <stdexcept>
#include <iostream>
#include <exception>
#include <utility>

// Create the requested number of worker threads with the given queue capacity
ThreadPool::ThreadPool(std::size_t thread_count, std::size_t max_queue_size)
    : max_queue_size(max_queue_size) {

    if (thread_count == 0) {
        throw std::invalid_argument("Thread count cannot be zero");
    }

    if (max_queue_size == 0) {
        throw std::invalid_argument("Queue size cannot be zero");
    }

    try {
        for (std::size_t i = 0; i < thread_count; i++) {
            workers.emplace_back([this]() {
                workerLoop();
            });
        }
    }
    catch (...) {
        // Stop already-created workers if another thread cannot be created.
        {
            std::lock_guard<std::mutex> lock(queue_mutex);
            stopping = true;
        }

        // Wake workers waiting on the condition variable.
        condition.notify_all();

        // Join every successfully created worker before rethrowing.
        for (std::thread& worker : workers) {
            if (worker.joinable()) {
                worker.join();
            }
        }

        throw;
    }
}


// Gracefully stop and join all worker threads 
ThreadPool::~ThreadPool(){
    {
        std::lock_guard<std::mutex> lock(queue_mutex);
        stopping = true;
    }

    // Wake sleeping workers so they can exit 
    condition.notify_all();

    // Wait until every worker finishes 
    for (std::thread& worker: workers){
        if (worker.joinable()){
            worker.join();
        }
    }
}

// Add a new task to the shared queue
bool ThreadPool::enqueue(std::function<void()> task) {
    //Reject empty tasks before adding them to the queue
    if (!task) return false;

    {
        std::lock_guard<std::mutex> lock(queue_mutex);

        // Reject tasks if shutdown has started or the queue is full
        if (stopping || tasks.size() >= max_queue_size) {
            return false;
        }

        tasks.push(std::move(task));
    }

    condition.notify_one();

    return true;
}

// Continuously retrieve and execute tasks
void ThreadPool::workerLoop(){
    while (true){
        std::function<void()> task;

        {
            std::unique_lock<std::mutex> lock(queue_mutex);

            // Sleep until a task arrives or shutdown begins
            condition.wait(lock, [this](){
                return stopping || !tasks.empty();
            });

            // Exit only when shutdown is requested and queue is empty 
            if(stopping && tasks.empty()){
                return;
            }

            task = std::move(tasks.front());
            tasks.pop();
        }

        // Execute the task without allowing exceptions to escape the worker thread
        try{
            task();
        }
        catch (const std::exception& e){
            std::cerr << "Worker task failed: "<< e.what() << '\n';
        }
        catch (...) {
            std::cerr << "Worker task failed due to an unknown exception\n";
        }
    }
}