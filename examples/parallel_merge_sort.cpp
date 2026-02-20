#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "locks/thread_pool.hpp"

namespace {

std::size_t parse_positive_int(const char* value, const char* name) {
  char* end = nullptr;
  const unsigned long long parsed = std::strtoull(value, &end, 10);
  if (end == value || *end != '\0' || parsed == 0) {
    throw std::invalid_argument(std::string("Invalid value for ") + name + ": " + value);
  }
  return static_cast<std::size_t>(parsed);
}

std::size_t compute_parallel_depth(std::size_t threads) {
  std::size_t depth = 0;
  std::size_t tasks = 1;
  while (tasks < threads) {
    tasks <<= 1;
    ++depth;
  }
  return depth;
}

void merge_sort_recursive(
    std::vector<int>& data,
    std::vector<int>& scratch,
    std::size_t begin,
    std::size_t end,
    locks::ThreadPool<>& pool,
    std::size_t depth,
    std::size_t grain_size) {
  const std::size_t size = end - begin;
  if (size <= grain_size) {
    std::sort(data.begin() + static_cast<std::ptrdiff_t>(begin),
              data.begin() + static_cast<std::ptrdiff_t>(end));
    return;
  }

  const std::size_t mid = begin + (size / 2);
  if (depth > 0) {
    auto left = pool.submit([&data, &scratch, begin, mid, &pool, depth, grain_size]() {
      merge_sort_recursive(data, scratch, begin, mid, pool, depth - 1, grain_size);
    });
    merge_sort_recursive(data, scratch, mid, end, pool, depth - 1, grain_size);
    left.get();
  } else {
    merge_sort_recursive(data, scratch, begin, mid, pool, depth, grain_size);
    merge_sort_recursive(data, scratch, mid, end, pool, depth, grain_size);
  }

  std::merge(data.begin() + static_cast<std::ptrdiff_t>(begin),
             data.begin() + static_cast<std::ptrdiff_t>(mid),
             data.begin() + static_cast<std::ptrdiff_t>(mid),
             data.begin() + static_cast<std::ptrdiff_t>(end),
             scratch.begin() + static_cast<std::ptrdiff_t>(begin));
  std::copy(scratch.begin() + static_cast<std::ptrdiff_t>(begin),
            scratch.begin() + static_cast<std::ptrdiff_t>(end),
            data.begin() + static_cast<std::ptrdiff_t>(begin));
}

void parallel_merge_sort(std::vector<int>& data, locks::ThreadPool<>& pool, std::size_t grain_size) {
  std::vector<int> scratch(data.size());
  const std::size_t depth = compute_parallel_depth(pool.thread_count());
  merge_sort_recursive(data, scratch, 0, data.size(), pool, depth, grain_size);
}

void print_usage() {
  std::cout << "Usage: parallel_merge_sort [--size N] [--threads N] [--grain N]\n";
}

}  // namespace

int main(int argc, char** argv) {
  std::size_t item_count = 10000000;
  std::size_t thread_count = std::max<std::size_t>(1, std::thread::hardware_concurrency());
  std::size_t grain_size = 1u << 14;

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--size" && i + 1 < argc) {
      item_count = parse_positive_int(argv[++i], "--size");
    } else if (arg == "--threads" && i + 1 < argc) {
      thread_count = parse_positive_int(argv[++i], "--threads");
    } else if (arg == "--grain" && i + 1 < argc) {
      grain_size = parse_positive_int(argv[++i], "--grain");
    } else if (arg == "--help") {
      print_usage();
      return 0;
    } else {
      std::cerr << "Unknown argument: " << arg << '\n';
      print_usage();
      return 1;
    }
  }

  std::vector<int> data(item_count);
  std::mt19937 rng(42);
  std::uniform_int_distribution<int> dist(std::numeric_limits<int>::min(),
                                          std::numeric_limits<int>::max());
  for (std::size_t i = 0; i < item_count; ++i) {
    data[i] = dist(rng);
  }

  std::vector<int> baseline = data;
  locks::ThreadPool<> pool(thread_count);

  const auto parallel_begin = std::chrono::steady_clock::now();
  parallel_merge_sort(data, pool, grain_size);
  const auto parallel_end = std::chrono::steady_clock::now();
  const std::chrono::duration<double> parallel_elapsed = parallel_end - parallel_begin;

  if (!std::is_sorted(data.begin(), data.end())) {
    std::cerr << "Parallel merge sort failed: output is not sorted.\n";
    return 2;
  }

  const auto baseline_begin = std::chrono::steady_clock::now();
  std::sort(baseline.begin(), baseline.end());
  const auto baseline_end = std::chrono::steady_clock::now();
  const std::chrono::duration<double> baseline_elapsed = baseline_end - baseline_begin;

  if (baseline != data) {
    std::cerr << "Validation failed: sorted outputs do not match baseline.\n";
    return 3;
  }

  const double parallel_millions_per_second =
      static_cast<double>(item_count) / parallel_elapsed.count() / 1'000'000.0;
  const double speedup = baseline_elapsed.count() / parallel_elapsed.count();

  std::cout << "Parallel merge sort completed\n";
  std::cout << "  items: " << item_count << '\n';
  std::cout << "  threads: " << thread_count << '\n';
  std::cout << "  grain: " << grain_size << '\n';
  std::cout << "  parallel: " << parallel_elapsed.count() << " s ("
            << parallel_millions_per_second << " M items/s)\n";
  std::cout << "  std::sort baseline: " << baseline_elapsed.count() << " s\n";
  std::cout << "  speedup: " << speedup << "x\n";

  return 0;
}

