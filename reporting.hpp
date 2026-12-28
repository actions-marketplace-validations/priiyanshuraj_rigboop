#pragma once
#include "native.hpp"

namespace rb {
inline string hint(const string &code) {
    const auto group=code.substr(0,code.find('.'));
    if (group=="feedback") return "Check the controller log, clock, units and reviewed joint limits.";
    if (code=="gate.pin") return "Restore the reviewed evidence or request a new independent review.";
    if (code=="gate.contact") return "Open the path in Studio and jump to the first recorded contact.";
    if (code=="gate.motion") return "Compare the deployed trajectory to the reviewed Motion CSV.";
    if (code=="gate.serial") return "Compare the serial report and calibration with the reviewed follower.";
    if (code=="gate.tracking") return "Review measured errors and configure the relevant degree or mm limits.";
    if (code=="gate.artifact") return "Restore the reviewed artifact or repeat the review for this revision.";
    if (group=="gate") return "Resolve the evidence gap and repeat the cell review.";
    if (group=="discovery") return "Review the inventory and give analyze explicit paths.";
    if (group=="action") return "Inspect consecutive frames and check the units of the step limit.";
    if (code=="serial.fixture") return "Review the fixture setup, encoder readings and calibration before further use.";
    if (code=="serial.moving"||code=="serial.torque") return "Stop the check and have an operator verify isolation and controller state.";
    if (code=="serial.voltage"||code=="serial.temperature") return "Have the integrator review power, temperature and device limits.";
    if (group=="serial" || group=="calibration")
        return "Compare the saved settings to a reviewed calibration for the same follower.";
    if (group=="model" && code.find("camera")!=string::npos)
        return "Match the recorded camera views and resolution to the policy inputs.";
    if (group=="model") return "Compare feature names, order and shapes with the exported policy.";
    if (group=="weights") return "Check that the ACT config and checkpoint come from the same export.";
    if (group=="rig") return "Review the rig manifest against the recording and calibration.";
    if (group=="time") return "Inspect timestamps and the declared frame rate within each episode.";
    if (group=="vector") return "Inspect the reported rows for invalid joint values or widths.";
    if (code=="drift") return "Review changed files before creating another baseline.";
    if (code=="required") return "Restore missing artifacts and confirm which checks ran.";
    if (code=="input") return "Run locally with --json for the input or connection error.";
    return "Check the recording metadata, shard order and episode boundaries.";
}

// Job summaries deliberately include only generated labels, counts and advice.
// Do not interpolate dataset strings, terminal examples or exception messages.
inline void summary(const J &data) {
    std::cout<<"## Rigboop "<<data.at("status").get<string>()<<"\n\n";
    if (data.contains("dataset")) {
        const auto &d=data.at("dataset");
        std::cout<<d.at("frames")<<" frames · "<<d.at("episodes")<<" episodes · "
                 <<d.at("fps")<<" fps\n\n";
    }
    std::cout<<"**Checks**";
    if (data.at("checks").empty()) std::cout<<" None completed";
    for (const auto &key:data.at("checks")) std::cout<<" `"<<key.get<string>()<<"`";
    std::cout<<"\n\n";
    if (data.contains("max_step"))
        std::cout<<"Maximum allowed action step per frame: "<<data.at("max_step")<<"\n\n";
    if (!data.at("issues").empty()) {
        std::cout<<"| Issue | Count | Next step |\n| --- | ---: | --- |\n";
        for (auto &[key,value]:data.at("issues").items())
            std::cout<<"| `"<<key<<"` | "<<value.at("count")<<" | "
                     <<value.at("hint").get<string>()<<" |\n";
    }
    std::cout<<"\n_Only the listed checks ran. A pass does not establish safe motion._\n\n";
}
} // namespace rb
