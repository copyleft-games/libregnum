-- What flesh gives and takes, from a script.  tests/test-flesh-level.c runs it.
flesh_done = 0

function flesh_update (delta)
	flesh.tension = 0.5
	if flesh.pressed >= 0 then
		flesh_done = flesh_done + 1
	end
end

function flesh_report ()
	flesh.female = 0.25
	flesh["build-mass"] = 90
	if flesh.tension ~= 0.5 or flesh["build-mass"] ~= 90 then
		flesh_done = 0
	end
end
