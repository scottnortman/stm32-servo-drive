#pragma once

// GEMS Hall velocity bench: measurement/protection range, not a speed command.
#define REPO_VELOCITY_SPEED_LIMIT_RPM 1000.0f
#define REPO_VELOCITY_SPEED_LIMIT_RAD_S (REPO_VELOCITY_SPEED_LIMIT_RPM * 0.10471975511965977462f)
