#pragma once

#include "zone_models.h"

#include <string>
#include <vector>

namespace s2m_zones
{

enum class ValidationSeverity : uint8_t
{
    Warning = 0,
    Error = 1
};

struct ValidationIssue
{
    ValidationSeverity severity = ValidationSeverity::Warning;
    std::string zoneId;
    std::string zoneName;
    std::string code;
    std::string message;
};

class ZoneValidator
{
public:
    static std::vector<ValidationIssue> ValidateDocument(
        const ZoneMapDocument& doc,
        int maxBeamBudget = 512);
};

} // namespace s2m_zones
