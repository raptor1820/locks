# Lock-Free MPMC Queue + Thread Pool (C++17)

This project includes:

- A bounded, lock-free MPMC ring buffer implemented with `std::atomic` and acquire/release ordering
- A thread pool that consumes tasks from the lock-free queue and supports `submit()` with `std::future`
- A benchmark comparing lock-free throughput against a `std::mutex` baseline queue
- A parallel merge-sort demo that distributes work across the pool and sorts 10M+ integers
- Google Test unit tests

## Build

```bash
cmake -S . -B build -DLOCKS_BUILD_TESTS=ON
cmake --build build --config Release
```

On WSL, if your environment injects Conda paths, prefer a clean build and keep
`LOCKS_USE_SYSTEM_GTEST=OFF` (default on non-MSVC):

```bash
rm -rf build
cmake -S . -B build -DLOCKS_BUILD_TESTS=ON -DLOCKS_USE_SYSTEM_GTEST=OFF
cmake --build build --config Release
```

## Run tests

```bash
ctest --test-dir build --output-on-failure
```

## Run benchmark

```bash
./build/queue_benchmark --producers 8 --consumers 8 --items 500000
```

## Run merge-sort demo (10M items default)

```bash
./build/parallel_merge_sort --size 10000000 --threads 8 --grain 16384
```

## Sanitizers

AddressSanitizer:

```bash
cmake -S . -B build-asan -DLOCKS_ENABLE_ASAN=ON -DLOCKS_BUILD_TESTS=ON
cmake --build build-asan --config RelWithDebInfo
ctest --test-dir build-asan --output-on-failure
```

ThreadSanitizer:

```bash
cmake -S . -B build-tsan -DLOCKS_ENABLE_TSAN=ON -DLOCKS_BUILD_TESTS=ON
cmake --build build-tsan --config RelWithDebInfo
ctest --test-dir build-tsan --output-on-failure
```
