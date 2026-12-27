# From a text to a sound in a host that has never heard of the program: the tool writes a module,
# this script finds it through its description, and a client written in C plays it.
file(REMOVE_RECURSE ${WORK})
set(folder "${WORK}/un été")
file(MAKE_DIRECTORY "${folder}" "${WORK}/modules")
function(run)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err ENCODING UTF-8)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${ARGN}\nexit ${result}\n${out}${err}")
    endif()
    string(REPLACE "\r\n" "\n" out "${out}")
    set(out "${out}" PARENT_SCOPE)
endfunction()
function(expect actual expected)
    if(NOT actual STREQUAL expected)
        message(SEND_ERROR "expected:\n${expected}\nactual:\n${actual}")
    endif()
endfunction()
# What the client should say of an entry, from the description alone.
function(told json entry result)
    foreach(key IN ITEMS role path unrepeatable)
        string(JSON ${key} GET "${json}" entries ${entry} ${key})
    endforeach()
    set(text "${role} ${path} ${unrepeatable}\n")
    # The words that are absent are left out.
    set(ports id direction type channels format optional bipolar)
    set(controls id)
    set(parameters id type group initial minimum maximum step unit unitText scale smoothing modulatable)
    set(state path format)
    set(buffers path kind type)
    set(before_group " (")
    set(after_group ")")
    set(before_minimum " from ")
    set(before_maximum " to ")
    set(before_step " by ")
    set(before_unit " in ")
    set(before_unitText " in ")
    foreach(list IN ITEMS ports controls parameters state buffers)
        string(JSON count LENGTH "${json}" entries ${entry} ${list})
        if(count EQUAL 0)
            continue()
        endif()
        math(EXPR last "${count} - 1")
        foreach(i RANGE ${last})
            set(words "")
            foreach(key IN LISTS ${list})
                string(JSON value ERROR_VARIABLE absent GET "${json}" entries ${entry} ${list} ${i} ${key})
                if(absent)
                    continue()
                endif()
                if(NOT DEFINED before_${key})
                    set(before_${key} " ")
                endif()
                string(APPEND words "${before_${key}}${value}${after_${key}}")
            endforeach()
            string(JSON choices ERROR_VARIABLE absent LENGTH "${json}" entries ${entry} ${list} ${i} choices)
            if(NOT absent)
                string(APPEND words ":")
                math(EXPR end "${choices} - 1")
                foreach(k RANGE ${end})
                    foreach(key IN ITEMS name id)
                        string(JSON ${key} GET "${json}" entries ${entry} ${list} ${i} choices ${k} ${key})
                    endforeach()
                    string(APPEND words " ${name}/${id}")
                endforeach()
            endif()
            string(REGEX REPLACE "s$" "" kind ${list})
            string(APPEND text "${kind}${words}\n")
        endforeach()
    endforeach()
    set(${result} "${text}" PARENT_SCOPE)
endfunction()

# Written now, long after the client was compiled.
file(WRITE "${folder}/inconnu.cyal" [=[
module written.today;
pub processor Echo {
    in audio<1> x;
    out audio<1> y;
    param float amount = 0.5 range(0.0, 1.0) id("amount");
    param double drift = 0.25 id("drift");
    state float last = 0.0;
    state bool odd = false id("parity");
    event drift { odd = false; }
    sample {
        y = x + last * amount;
        if (odd) { y += float(drift); }
        last = x * 0.5;
        odd = !odd;
    }
}
]=])
# Everything that a host has to know of an entry, in values without rounding.
file(WRITE "${folder}/tout.cyal" [=[
module written.whole;
pub processor Whole {
    in audio<2> x;
    in optional audio<5.1> around;
    out audio<2> y;
    out audio<3, discrete> spare;
    out control<bipolar> way;
    out control level;
    param double time = 0.25 range(0.0, 0.5) unit(seconds) smooth(0.125) group("Écho / délai") id("time");
    param float drive = 2.0 range(1.0, 64.0) scale(logarithmic) unit("x") modulation(off) id("drive");
    param double count = 3.0 range(1.0, 8.0) step(0.5) unit(beats) id("count");
    param choice shape = round choices(square id("sq"), round id("rd"), flat id("flat")) id("shape");
    param bool on = true group("Écho / délai") id("on");
    unrepeatable;
    latency = 3.0;
    tail = endless;
    state delay<2> line(0.5 * sampleRate) id("line");
    state double turns[5] = 0.0 id("turns");
    state bool seen[2] = false id("seen");
    state double n = 0.0 id("n");
    sample {
        line.write(x);
        y = line.read(3.0 + time * 100.0) * drive;
        turns[n] += time;
        seen[1] = !seen[1];
        n += 1.0;
        if (n >= 5.0) { n = 0.0; }
        if (shape == shape.square) { y[1] = float(turns[n] * count); }
        if (around.connected) { y[0] = around[3]; }
        if (!seen[1]) { y[0] += 1.0; }
        spare = 0.0;
        way = -x[1];
        if (on) { level = y[0]; } else { level = 0.0; }
    }
}
]=])
file(COPY ${SOURCE}/examples/Trim.cyal ${SOURCE}/examples/ReferenceVoice.cyal DESTINATION "${folder}")
run(${TOOL} build "${folder}/inconnu.cyal" --output "${WORK}/modules/inconnu.dll")
run(${TOOL} build "${folder}/tout.cyal" --output "${WORK}/modules/tout.dll")
run(${TOOL} build "${folder}/ReferenceVoice.cyal" --output "${WORK}/modules/ReferenceVoice.dll")
run(${TOOL} build "${folder}/Trim.cyal") # Beside its source, in a folder with a space and accents.
if(NOT EXISTS "${folder}/Trim.dll")
    message(FATAL_ERROR "the module is not beside its source")
endif()
file(COPY "${folder}/Trim.dll" "${folder}/Trim.dll.json" DESTINATION "${WORK}/modules")

set(Trim --input 1,0.5 --event 3:amount=1.5)
set(Echo --event 5:amount=0.125 --event 9:drift=-2)
set(Whole --input 1,0.5,0,0,0,0,0,0 --unconnected around --event 3:shape=sq --event 5:drive=8,40 --modulation 9:time=0.25,100
    --event 30:time=0.125 --event 100:shape=rd --event 120:on=0)
set(ReferenceVoice --event 5:frequency=220 --event 5:gate=1 --event 37:frequency=330 --event 101:gate=0)
set(SteppedVoice ${ReferenceVoice})
# The arguments of the tool in the words of the client, which chooses the signal itself.
function(spoken result)
    set(words "")
    list(LENGTH ARGN count)
    math(EXPR last "${count} - 1")
    foreach(i RANGE 0 ${last} 2)
        list(SUBLIST ARGN ${i} 2 pair)
        list(POP_FRONT pair option value)
        if(option STREQUAL "--event")
            list(APPEND words "${value}")
        elseif(option STREQUAL "--modulation")
            string(REPLACE ":" ":modulation/" value "${value}")
            list(APPEND words "${value}")
        elseif(option MATCHES "^--(unconnected|rate)$")
            list(APPEND words "${CMAKE_MATCH_1}=${value}")
        endif()
    endforeach()
    set(${result} "${words}" PARENT_SCOPE)
endfunction()
file(GLOB found "${WORK}/modules/*.json")
list(LENGTH found count)
expect("${count}" 4)
set(played "")
foreach(description IN LISTS found)
    file(READ "${description}" json)
    foreach(key IN ITEMS library function abi module)
        string(JSON ${key} GET "${json}" ${key})
    endforeach()
    expect("${abi}" 5)
    if(library STREQUAL "Trim.dll")
        set(source Trim)
    else()
        string(REPLACE ".dll" "" source "${library}")
    endif()
    string(JSON entries LENGTH "${json}" entries)
    math(EXPR last "${entries} - 1")
    foreach(entry RANGE ${last})
        string(JSON name GET "${json}" entries ${entry} name)
        if(NOT DEFINED ${name})
            continue()
        endif()
        spoken(events ${${name}})
        run(${CLIENT} "${WORK}/modules/${library}" ${function} ${name} 160 ${events})
        set(client "${out}")
        told("${json}" ${entry} expected)
        set(sound "")
        foreach(engine IN ITEMS evaluator jit)
            run(${TOOL} render "${folder}/${source}.cyal" --entry ${name} --frames 160 --engine ${engine} ${${name}})
            if(sound)
                expect("${out}" "${sound}")
            endif()
            set(sound "${out}")
        endforeach()
        # The same numbers, although the client writes them with nine digits.
        string(REGEX MATCHALL "[^\n]*\n" lines "${client}")
        string(LENGTH "${expected}" size)
        string(SUBSTRING "${client}" 0 ${size} shown)
        expect("${shown}" "${expected}")
        string(SUBSTRING "${client}" ${size} -1 samples)
        file(WRITE "${WORK}/${name}.client" "${samples}")
        file(WRITE "${WORK}/${name}.engine" "${sound}")
        run(${CLIENT} --compare "${WORK}/${name}.client" "${WORK}/${name}.engine")
        string(APPEND played "${name};")
    endforeach()
endforeach()
expect("${played}" "ReferenceVoice;SteppedVoice;Trim;Echo;Whole;")
# The programs of the examples, by their samples alone.
function(sounds example entry)
    if(NOT EXISTS "${WORK}/${example}.dll")
        run(${TOOL} build ${SOURCE}/examples/${example}.cyal --output "${WORK}/${example}.dll")
    endif()
    spoken(events ${ARGN})
    run(${CLIENT} "${WORK}/${example}.dll" cyal_module ${entry} 1600 ${events})
    string(REGEX REPLACE "^.*\n(processor|effect) [^\n]*\n" "" out "\n${out}")
    string(REGEX REPLACE "(^|\n)(port|parameter|state|buffer) [^\n]*" "" out "\n${out}")
    file(WRITE "${WORK}/${entry}.client" "${out}")
    foreach(engine IN ITEMS evaluator jit)
        run(${TOOL} render ${SOURCE}/examples/${example}.cyal --entry ${entry} --frames 1600
            --engine ${engine} ${ARGN})
        file(WRITE "${WORK}/${entry}.${engine}" "${out}")
        run(${CLIENT} --compare "${WORK}/${entry}.client" "${WORK}/${entry}.${engine}")
    endforeach()
endfunction()
sounds(StereoFilter StereoFilter --input 1,0.5 --event 10:cutoff=200,300 --modulation 100:cutoff=5000,1000
    --event 200:listen=sides --event 700:gain=0.5)
sounds(Compressor Compressor --input 1,0.5,1,0.5 --unconnected side --event 0:threshold=0.5)
sounds(Compressor Compressor --input 1,0.5,0.333333343,0.25 --event 100:amount=1,50)
sounds(Echo Echo --input 1,0.5 --rate 44100 --event 0:time=0.01 --event 0:cross=0.25 --event 900:time=0.015)
sounds(Limiter Limiter --input 1,0.5 --event 300:ceiling=0.25,100)
sounds(Limiter Removed --input 1,0.5 --event 300:ceiling=0.25)
# Notes, controls and the song: what a host without NoteRouter.h receives. The second half of the
# signal goes on in another instance.
run(${TOOL} build ${SOURCE}/examples/StudioKeys.cyal --output "${WORK}/keys.dll")
file(READ "${WORK}/keys.dll.json" json)
function(asked entry name frames expected)
    run(${CLIENT} "${WORK}/keys.dll" cyal_module ${name} ${frames} ${ARGN})
    told("${json}" ${entry} description)
    expect("${out}" "${description}${expected}")
endfunction()
string(JSON function GET "${json}" function)
expect("${function}" cyal_module)
asked(0 StudioKeys 20 "action 0 kind 4 port 2 channel 1: 41 1
action 2 kind 0 port 0 channel 1: 60 0.5
action 12 kind 16 port 1 channel 1: 0 0
action 15 kind 18 port 0 channel 1: 0 0.5
action 15 kind 17 port 1 channel 1: 0 0
action 16 kind 4 port 2 channel 1: 21 0.75
" 2:midi/0/0=48 12:midi/0/0=72 15:midi/1/4=21 16:control/0=0.75)
asked(1 Metronome 4096 "action 0 kind 0 port 0 channel 1: 88 0.8
action 600 kind 1 port 0 channel 1: 88 0
" 0:length=0.025)
# The object file alone, for a host that links or loads it by itself.
run(${TOOL} build ${SOURCE}/examples/Trim.cyal --output "${folder}/Trim.obj")
file(READ "${folder}/Trim.obj" machine LIMIT 2 HEX)
expect("${machine}" "6486") # For x64.
if(EXISTS "${folder}/Trim.obj.json")
    message(SEND_ERROR "an object file has no description")
endif()
