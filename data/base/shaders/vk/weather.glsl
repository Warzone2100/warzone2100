// Weather constants (must match gfx_api::constant_buffer_type<SHADER_WEATHER>)

#define WEATHER_CELLS 1024
#define WEATHER_HOT_SPOTS 16

layout(std140, set = 0, binding = 0) uniform cbuffer {
	mat4 projectionMatrix;
	mat4 viewMatrix;
	mat4 modelUVLightmapMatrix;
	vec4 boxOrigin;   // xyz = the box's low corner (drawn coordinates: x, height, -map y), w = 1 for snow
	vec4 boxSize;     // xyz = the box's size, w = seconds (wrapped) for the snow's sway
	vec4 grid;        // xy = first column and row of cells, z = columns, w = cell size (world units)
	vec4 classes[4];  // each speed class: x = distance fallen (modulo the box's height), y = fall speed (units/s),
	                  // z = times fallen through the box (wrapped)
	vec4 velocity;    // xyz = the rain's mean velocity (units/s), w = streak length (s)
	vec4 shape;       // x = width (world units), y = minimum width (pixels), z = alpha, w = sway (world units)
	vec4 color;       // rgb = a drop's color in sunlight
	vec4 tint;        // rgb = a drop's color, w = 1 for linear lighting
	vec4 viewport;    // xy = viewport size (pixels), zw = distances from the camera over which drops fade in
	vec4 eyePosition; // xyz = the eye (drawn coordinates), w = drops in each cell
	vec4 timing;      // x = seconds since the weather started, y = since it stopped (-1 while it hasn't),
	                  // z = seconds over which drops join or leave,
	                  // w = distance below the top over which they fade in
	vec4 windWindow;  // the wind texture: xy = its origin (map x, y), zw = 1 / its size
	vec4 wind;        // x = longest shift the wind texture can hold, y = distance its fastest air moved since it was written,
	                  // z = height above the ground where it has no more effect, w = height of the ground
	vec4 hotSpots[WEATHER_HOT_SPOTS]; // xyz = center (drawn coordinates), w = radius (0 after the last one)
	vec4 hotTimes[WEATHER_HOT_SPOTS]; // x = seconds since it got hot, y = since it cooled down
#include "../smoke_light_grid.glsl"
	ivec4 cells[WEATHER_CELLS / 4]; // the cells in view (row * columns + column)
};
