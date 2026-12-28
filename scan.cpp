// Fixed-width Arrow batch validation. A rejected batch is replayed by the
// reference scanner to produce exactly the same row-level diagnostics.
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <tuple>
#include <vector>

namespace py = pybind11;
using I64 = std::int64_t;
using Episode = std::tuple<I64, I64, double>;
using Bounds = std::pair<float, float>;

namespace {
// Hold each buffer export for the full call. memcpy handles unaligned slices.
template <typename T>
class Column {
    py::buffer_info data;
public:
    Column(const py::buffer& buffer, std::size_t count) : data(buffer.request()) {
        if (data.ndim != 1 || data.itemsize != 1 || data.strides[0] != 1 ||
            data.size < 0 || static_cast<std::size_t>(data.size) != count * sizeof(T))
            throw py::value_error("Unexpected column buffer size or stride");
    }
    T operator[](std::size_t index) const {
        T value;
        std::memcpy(&value, static_cast<const char*>(data.ptr) + index * sizeof(T), sizeof(T));
        return value;
    }
};

bool accumulate(const Column<float>& column, std::size_t row, std::vector<Bounds>& ranges) {
    for (std::size_t j = 0; j < ranges.size(); ++j) {
        const float value = column[row * ranges.size() + j];
        if (!std::isfinite(value)) return false;
        auto& [lo, hi] = ranges[j];
        lo = std::min(lo, value);
        hi = std::max(hi, value);
    }
    return true;
}

py::object scan_batch(const py::buffer& indices, const py::buffer& episodes,
                      const py::buffer& frames, const py::buffer& timestamps,
                      const py::buffer& states, const py::buffer& actions,
                      std::size_t rows, std::size_t ns, std::size_t na, double fps,
                      I64 total_episodes, I64 start, I64 previous, I64 length, double last) {
    if (rows == 0 || rows > 4096 || !ns || !na || ns > 4096 || na > 4096 ||
        !(fps > 0) || !std::isfinite(fps) || start < 0 || length < 0 ||
        start > std::numeric_limits<I64>::max() - 4096 || length > start)
        throw py::value_error("Invalid scanner dimensions or state");

    const Column<I64> index(indices, rows), episode(episodes, rows), frame(frames, rows);
    const Column<float> time(timestamps, rows), state(states, rows * ns), action(actions, rows * na);
    constexpr float inf = std::numeric_limits<float>::infinity();
    std::vector<Bounds> state_ranges(ns, {inf, -inf}), action_ranges(na, {inf, -inf});
    std::vector<Episode> updates;
    for (std::size_t i = 0; i < rows; ++i) {
        const auto ep = episode[i];
        const double t = time[i];
        if (index[i] != start + static_cast<I64>(i) || ep < 0 || ep >= total_episodes ||
            !std::isfinite(t) || t < 0) return py::none();
        if (ep != previous) {
            if (ep < previous) return py::none();
            if (i) updates.emplace_back(previous, length, last);
            previous = ep;
            length = 0;
        }
        if (frame[i] != length) return py::none();
        if (length && (t <= last || std::abs((t - last) * fps - 1.0) > 0.5))
            return py::none();
        if (!accumulate(state, i, state_ranges) || !accumulate(action, i, action_ranges))
            return py::none();
        last = t;
        ++length;
    }
    updates.emplace_back(previous, length, last);
    return py::make_tuple(updates, state_ranges, action_ranges);
}
}  // namespace

PYBIND11_MODULE(_rigboop_native, module) {
    module.def("scan_batch", &scan_batch, "Validate one dense LeRobot batch.");
}
