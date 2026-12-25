#include "adapters/json_file_repository.hpp"

#include "adapters/table_units.hpp"
#include "domain/common/units.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace simcore {

namespace {

using nlohmann::json;

json readJson(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error("cannot open " + path.string());
    }
    try {
        return json::parse(file);
    } catch (const json::exception& error) {
        throw std::runtime_error("invalid JSON in " + path.string() + ": " + error.what());
    }
}

std::vector<double> convertAll(const json& values, const std::string& unit) {
    std::vector<double> result;
    result.reserve(values.size());
    for (const json& value : values) {
        result.push_back(table_units::toSi(unit, value.get<double>()));
    }
    return result;
}

struct LoadedTable {
    Table2D table;
    TableDescriptor descriptor;
};

LoadedTable loadTable(const std::filesystem::path& path, bool editable) {
    const json data = readJson(path);
    const std::string unit = data.at("unit").get<std::string>();
    const json& xAxis = data.at("xAxis");
    const json& yAxis = data.at("yAxis");
    std::vector<double> values;
    for (const json& row : data.at("values")) { // values[y][x], row by row
        const std::vector<double> converted = convertAll(row, unit);
        values.insert(values.end(), converted.begin(), converted.end());
    }
    Table2D table(convertAll(xAxis.at("bins"), xAxis.at("unit").get<std::string>()),
                  convertAll(yAxis.at("bins"), yAxis.at("unit").get<std::string>()),
                  std::move(values));
    TableDescriptor descriptor{data.at("id").get<std::string>(),
                               data.value("name", ""),
                               unit,
                               {xAxis.value("name", "x"), xAxis.at("unit").get<std::string>()},
                               {yAxis.value("name", "y"), yAxis.at("unit").get<std::string>()},
                               data.value("min", 0.0),
                               data.value("max", 0.0),
                               editable};
    return {std::move(table), std::move(descriptor)};
}

double rpm(const json& data, const char* key) {
    return units::rpmToRadS(data.at(key).get<double>());
}

ExhaustGeometry parseExhaustGeometry(const json& exhaust) {
    return {exhaust.at("primaryLength_m").get<std::vector<double>>(),
            exhaust.at("primaryDiameter_m").get<double>(),
            exhaust.at("collectorGroups").get<std::vector<std::vector<int>>>(),
            exhaust.at("collectorLength_m").get<double>(),
            exhaust.at("collectorDiameter_m").get<double>(),
            exhaust.at("mergeGroups").get<bool>(),
            exhaust.at("tailpipeLength_m").get<double>(),
            exhaust.at("tailpipeDiameter_m").get<double>()};
}

ExhaustPulseShapes parsePulseShapes(const json& data) {
    ExhaustPulseShapes shapes;
    shapes.duration_deg = data.at("duration_deg").get<double>();
    shapes.speedBins_rad_s = convertAll(data.at("rpmBins"), "1/min");
    shapes.loadBins = data.at("loadBins").get<std::vector<double>>();
    const json& rows = data.at("values");
    if (rows.empty() || rows.size() != shapes.speedBins_rad_s.size() * shapes.loadBins.size()) {
        throw std::runtime_error("exhaust pulses need one row per load and speed bin");
    }
    shapes.points = rows.front().size();
    for (const json& row : rows) {
        const auto values = row.get<std::vector<float>>();
        if (values.size() != shapes.points) {
            throw std::runtime_error("all exhaust pulses need the same number of points");
        }
        shapes.values.insert(shapes.values.end(), values.begin(), values.end());
    }
    return shapes;
}

AfterburnParameters parseAfterburn(const json& afterburn) {
    return {afterburn.at("lateCombustionStart_deg").get<double>(),
            afterburn.at("lateCombustionSpan_deg").get<double>(),
            afterburn.at("lateCombustionMax").get<double>(),
            afterburn.at("afterburnEfficiency").get<double>(),
            afterburn.at("catalystTimeConstant_s").get<double>(),
            units::celsiusToKelvin(afterburn.at("catalystInitial_C").get<double>())};
}

ThermalParameters parseThermal(const json& thermal) {
    return {thermal.at("exhaustHeatLoss_W_per_K").get<double>(),
            thermal.at("catalystFlowScale_kg_s").get<double>(),
            thermal.at("heatCapacity_J_per_K").get<double>(),
            thermal.at("coldFrictionFactor").get<double>()};
}

ColdStartParameters parseColdStart(const json& coldStart) {
    return {units::rpmToRadS(coldStart.at("idleRaise_rpm").get<double>()),
            units::rpmToRadS(coldStart.at("catalystHeatingRaise_rpm").get<double>()),
            coldStart.at("catalystHeatingRetard_deg").get<double>(),
            units::celsiusToKelvin(coldStart.at("catalystLightOff_C").get<double>()),
            coldStart.at("idleAirFactor").get<double>()};
}

DrivetrainParameters parseDrivetrain(const json& drivetrain) {
    DrivetrainParameters parameters{
        drivetrain.at("gearRatios").get<std::vector<double>>(),
        drivetrain.at("finalDriveRatio").get<double>(),
        drivetrain.at("efficiency").get<double>(),
        drivetrain.at("wheelRadius_m").get<double>(),
        drivetrain.at("vehicleMass_kg").get<double>(),
        drivetrain.at("wheelInertia_kg_m2").get<double>(),
        drivetrain.at("dragArea_m2").get<double>(),
        drivetrain.at("rollingResistance").get<double>(),
        drivetrain.at("clutchMaxTorque_Nm").get<double>(),
        drivetrain.at("clutchReleaseTime_s").get<double>(),
        drivetrain.at("shiftTime_s").get<double>(),
        drivetrain.at("shiftEngageTime_s").get<double>(),
        units::kmhToMs(drivetrain.at("launchMaxSpeed_kmh").get<double>()),
        rpm(drivetrain, "stallSpeed_rpm"),
        drivetrain.at("brakeMaxDeceleration_m_s2").get<double>(),
        drivetrain.at("brakeHoldFactor").get<double>()};
    if (parameters.gearRatios.empty() ||
        std::any_of(parameters.gearRatios.begin(), parameters.gearRatios.end(),
                    [](double ratio) { return ratio <= 0.0; })) {
        throw std::runtime_error("drivetrain.gearRatios needs at least one positive ratio");
    }
    return parameters;
}

KnockParameters parseKnock(const json& knock) {
    std::vector<double> speeds;
    for (const json& value : knock.at("limit_rpm")) {
        speeds.push_back(units::rpmToRadS(value.get<double>()));
    }
    return {Table1D(std::move(speeds), knock.at("limitOffset_deg").get<std::vector<double>>()),
            knock.at("pressureSlope_deg_per_kPa").get<double>(),
            knock.at("temperatureSlope_deg_per_K").get<double>(),
            knock.at("octaneSlope_deg_per_RON").get<double>(),
            knock.at("lambdaSlope_deg").get<double>(),
            knock.at("referenceOctane_RON").get<double>(),
            knock.at("referenceLambda").get<double>(),
            knock.at("scale_deg").get<double>(),
            knock.at("torqueLossPerIndex").get<double>()};
}

constexpr const char* kTurboType = "turbo"; // the other charging types are superchargers

CompressorParameters parseCompressor(const json& compressor) {
    return {compressor.at("wheelDiameter_m").get<double>(),
            compressor.at("peakFlowCoefficient").get<double>(),
            compressor.at("chokeFlowCoefficient").get<double>(),
            compressor.at("headCoefficient").get<double>(),
            compressor.at("shutoffHeadCoefficient").get<double>(),
            compressor.at("workCoefficient").get<double>(),
            compressor.at("workSlope").get<double>()};
}

SuperchargerType parseSuperchargerType(const std::string& type) {
    if (type == "roots") {
        return SuperchargerType::Roots;
    }
    if (type == "screw") {
        return SuperchargerType::Screw;
    }
    if (type == "centrifugal") {
        return SuperchargerType::Centrifugal;
    }
    throw std::runtime_error("unknown charging type '" + type + "'");
}

SuperchargerParameters parseSupercharger(const json& charging) {
    const SuperchargerType type = parseSuperchargerType(charging.at("type").get<std::string>());
    std::optional<DisplacementParameters> displacement;
    std::optional<CompressorParameters> compressor;
    if (type == SuperchargerType::Centrifugal) {
        compressor = parseCompressor(charging.at("compressor"));
    } else {
        const json& rotors = charging.at("rotors");
        displacement = {rotors.at("volumePerRevolution_m3").get<double>(),
                        rotors.at("volumetricEfficiency").get<double>(),
                        rotors.at("leakage_kg_s_per_Pa").get<double>(),
                        rotors.at("isentropicEfficiency").get<double>(),
                        rotors.at("lobesPerRotor").get<int>()};
    }
    const json& drive = charging.at("drive");
    const json& air = charging.at("airPath");
    const json& bypass = charging.at("bypass");
    return {type,
            displacement,
            compressor,
            drive.at("beltRatio").get<double>(),
            drive.at("internalGearRatio").get<double>(),
            drive.at("efficiency").get<double>(),
            drive.at("dragTorque_Nm").get<double>(),
            air.at("volume_m3").get<double>(),
            air.at("ductArea_m2").get<double>(),
            air.at("ductLength_m").get<double>(),
            air.at("intercoolerEffectiveness").get<double>(),
            air.at("intercoolerLoss_Pa_s2_per_kg2").get<double>(),
            air.at("temperatureLag_s").get<double>(),
            bypass.at("area_m2").get<double>(),
            bypass.at("dischargeCoefficient").get<double>(),
            units::kpaToPa(bypass.at("openingDifference_kPa").get<double>()),
            units::kpaToPa(bypass.at("span_kPa").get<double>()),
            bypass.at("lag_s").get<double>()};
}

ChargingParameters parseCharging(const json& charging) {
    const json& turbine = charging.at("turbine");
    const json& shaft = charging.at("shaft");
    const json& air = charging.at("airPath");
    const json& wastegate = charging.at("wastegate");
    const json& blowOff = charging.at("blowOff");
    return {parseCompressor(charging.at("compressor")),
            {turbine.at("wheelDiameter_m").get<double>(),
             turbine.at("flowCapacity_kg_sqrtK_per_sPa").get<double>(),
             turbine.at("peakEfficiency").get<double>(),
             turbine.at("optimalBladeSpeedRatio").get<double>(),
             wastegate.at("flowCapacity_kg_sqrtK_per_sPa").get<double>(),
             turbine.at("afterburnShare").get<double>()},
            shaft.at("inertia_kg_m2").get<double>(),
            shaft.at("friction_Nms").get<double>(),
            shaft.at("mechanicalEfficiency").get<double>(),
            rpm(shaft, "initialSpeed_rpm"),
            air.at("volume_m3").get<double>(),
            air.at("ductArea_m2").get<double>(),
            air.at("ductLength_m").get<double>(),
            air.at("intercoolerEffectiveness").get<double>(),
            air.at("intercoolerLoss_Pa_s2_per_kg2").get<double>(),
            air.at("temperatureLag_s").get<double>(),
            units::kpaToPa(wastegate.at("spring_kPa").get<double>()),
            units::kpaToPa(wastegate.at("span_kPa").get<double>()),
            wastegate.at("lag_s").get<double>(),
            blowOff.at("area_m2").get<double>(),
            blowOff.at("dischargeCoefficient").get<double>(),
            units::kpaToPa(blowOff.at("openingDifference_kPa").get<double>()),
            units::kpaToPa(blowOff.at("closingGauge_kPa").get<double>()),
            blowOff.at("lag_s").get<double>()};
}

/// Every cylinder needs a primary pipe and must flow into exactly one collector group.
void validateExhaustGeometry(const ExhaustGeometry& exhaust, int cylinders) {
    if (exhaust.primaryLength_m.size() != static_cast<std::size_t>(cylinders)) {
        throw std::runtime_error("exhaust.primaryLength_m needs one entry per cylinder");
    }
    std::vector<int> seen(static_cast<std::size_t>(cylinders), 0);
    for (const std::vector<int>& group : exhaust.collectorGroups) {
        for (const int cylinder : group) {
            if (cylinder < 1 || cylinder > cylinders) {
                throw std::runtime_error("exhaust.collectorGroups names cylinder " +
                                         std::to_string(cylinder) + ", which does not exist");
            }
            ++seen[static_cast<std::size_t>(cylinder - 1)];
        }
    }
    if (std::any_of(seen.begin(), seen.end(), [](int count) { return count != 1; })) {
        throw std::runtime_error("exhaust.collectorGroups must contain every cylinder once");
    }
}

} // namespace

JsonFileRepository::JsonFileRepository(std::filesystem::path sharedDir)
    : sharedDir_(std::move(sharedDir)) {}

LoadedEngine JsonFileRepository::load(const std::string& engineId) const {
    const std::filesystem::path path = sharedDir_ / "engines" / (engineId + ".json");
    const json data = readJson(path);
    try {
        const json& intake = data.at("intake");
        const json& combustion = data.at("combustion");
        const json& friction = data.at("friction");
        const json& tables = data.at("tables");
        const auto charging = data.find("charging");
        const bool turbo =
            charging != data.end() && charging->at("type").get<std::string>() == kTurboType;

        // ECU tune tables are editable; ignitionMbt is a property of the engine model.
        constexpr std::array kTableKeys = {"ve", "lambdaTarget", "ignition", "ignitionMbt"};
        std::vector<LoadedTable> loaded;
        for (const char* key : kTableKeys) {
            const bool editable = std::string(key) != "ignitionMbt";
            loaded.push_back(loadTable(sharedDir_ / tables.at(key).get<std::string>(), editable));
        }

        // Tables only charged engines have.
        const auto loadOptional = [&](const char* key) -> std::optional<Table2D> {
            if (!tables.contains(key)) {
                return std::nullopt;
            }
            loaded.push_back(loadTable(sharedDir_ / tables.at(key).get<std::string>(), true));
            return loaded.back().table;
        };
        std::optional<Table2D> boostTarget = loadOptional("boostTarget");
        std::optional<Table2D> wastegateDuty = loadOptional("wastegateDuty");
        std::optional<Table2D> iatCorrection = loadOptional("iatIgnitionCorrection");
        // Engine property from the 0D model, not shown as an ECU table (research.md §7.6a).
        std::optional<Table2D> headerGain;
        if (tables.contains("headerGain")) {
            headerGain =
                loadTable(sharedDir_ / tables.at("headerGain").get<std::string>(), false).table;
        }

        EngineDefinition definition{
            data.at("id").get<std::string>(),
            data.at("name").get<std::string>(),
            data.at("cylinders").get<int>(),
            data.at("bore_m").get<double>(),
            data.at("stroke_m").get<double>(),
            data.at("compressionRatio").get<double>(),
            data.at("firingOrder").get<std::vector<int>>(),
            data.at("firingAngles_deg").get<std::vector<double>>(),
            rpm(data, "idle_rpm"),
            rpm(data, "revLimit_rpm"),
            rpm(data, "revLimitHysteresis_rpm"),
            data.at("inertia_kg_m2").get<double>(),
            {intake.at("manifoldVolume_m3").get<double>(),
             intake.at("throttleDiameter_m").get<double>(),
             intake.at("throttleClosedAngle_deg").get<double>(),
             intake.at("throttleDischargeCoefficient").get<double>(),
             intake.at("throttleLeakArea_m2").get<double>()},
            {combustion.at("indicatedEfficiencyBase").get<double>(),
             combustion.at("lambdaOptimum").get<double>(),
             combustion.at("lambdaCurvature").get<double>(),
             combustion.at("ignitionCurvature_per_deg2").get<double>(),
             combustion.at("coolingFraction").get<double>()},
            {units::kpaToPa(friction.at("fmep_c0_kPa").get<double>()),
             units::kpaToPa(friction.at("fmep_c1_kPa_per_krpm").get<double>()),
             units::kpaToPa(friction.at("fmep_c2_kPa_per_krpm2").get<double>())},
            data.at("accessoryTorque_Nm").get<double>(),
            data.at("exhaust").at("backpressureCoefficient_Pa_s2_per_kg2").get<double>(),
            {loaded[0].table, loaded[1].table, loaded[2].table, loaded[3].table,
             std::move(boostTarget), std::move(wastegateDuty), std::move(iatCorrection),
             std::move(headerGain)},
            parseExhaustGeometry(data.at("exhaust")),
            {rpm(data.at("overrunFuelCut"), "enter_rpm"),
             rpm(data.at("overrunFuelCut"), "exit_rpm"),
             data.at("overrunFuelCut").at("closedThrottle").get<double>()},
            parseAfterburn(data.at("afterburn")),
            parseThermal(data.at("thermal")),
            parseColdStart(data.at("coldStart")),
            parseDrivetrain(data.at("drivetrain")),
            parseKnock(data.at("knock")),
            parsePulseShapes(
                readJson(sharedDir_ / data.at("exhaust").at("pulses").get<std::string>())),
            turbo ? std::optional(parseCharging(*charging)) : std::nullopt,
            charging != data.end() && !turbo ? std::optional(parseSupercharger(*charging))
                                             : std::nullopt};

        const auto cylinders = static_cast<std::size_t>(definition.cylinders);
        if (definition.firingOrder.size() != cylinders ||
            definition.firingAngles_deg.size() != cylinders) {
            throw std::runtime_error(
                "firingOrder and firingAngles_deg need one entry per cylinder");
        }
        validateExhaustGeometry(definition.exhaustGeometry, definition.cylinders);
        std::vector<TableDescriptor> descriptors;
        for (const LoadedTable& table : loaded) {
            descriptors.push_back(table.descriptor);
        }
        return {std::move(definition), std::move(descriptors)};
    } catch (const json::exception& error) {
        throw std::runtime_error("invalid engine definition " + path.string() + ": " +
                                 error.what());
    }
}

std::vector<EngineInfo> JsonFileRepository::list() const {
    std::vector<EngineInfo> engines;
    for (const auto& entry : std::filesystem::directory_iterator(sharedDir_ / "engines")) {
        if (entry.path().extension() == ".json") {
            const json data = readJson(entry.path());
            engines.push_back(
                {data.at("id").get<std::string>(), data.at("name").get<std::string>()});
        }
    }
    std::sort(engines.begin(), engines.end(),
              [](const EngineInfo& a, const EngineInfo& b) { return a.id < b.id; });
    return engines;
}

} // namespace simcore
