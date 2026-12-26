-- SPDX-License-Identifier: AGPL-3.0-or-later
-- What is soft, set and read from a script.  tests/test-soft-things.c runs it.
soft_done = 0

function near (a, b)
	return math.abs (a - b) < 0.0001
end

function try (thing, name, value)
	thing[name] = value
	if thing[name] == value or (type (value) == "number" and near (thing[name], value)) then
		soft_done = soft_done + 1
	end
end

try (rod, "radius", 0.004)
try (spring, "wire", 0.003)
try (block, "material", "soft-foam")
try (cushion, "filling", "feathers")
try (bed, "pressure", 2500)
try (rope, "length", 1.5)
try (cloth, "roughness", 0.8)
try (flesh, "female", 0.25)
try (living, "strength", 0.7)
try (coat, "material", "dog-coat")
