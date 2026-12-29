# ctest data_pack: tools/data_pack.py writes a pack from tests/fixtures/data_pack*, then
# bliss_smoke --data-pack checks it holds exactly these files, in this order (shell/data_pack_test.inc).
#   cmake -DPYTHON=... -DSMOKE=... -DSRC=<bliss> -DOUT=<file.bdp> -P tests/data_pack_test.cmake
execute_process(COMMAND "${PYTHON}" "${SRC}/tools/data_pack.py" --out "${OUT}"
                        --dir "@${SRC}/tests/fixtures/data_pack" --dir "1:@${SRC}/tests/fixtures/data_pack2"
                        --ext .json --game test
                RESULT_VARIABLE r)
if(NOT r EQUAL 0)
    message(FATAL_ERROR "tools/data_pack.py failed (${r})")
endif()
set(D "${SRC}/tests/fixtures/data_pack")
execute_process(COMMAND "${SMOKE}" --data-pack "${OUT}"
                        "empty.json=${D}/empty.json" "items.json=${D}/items.json"
                        "rooms/a.json=${D}/rooms/a.json" "rooms/b.json=${D}/rooms/b.json"
                        "1:entry.json=${SRC}/tests/fixtures/data_pack2/entry.json"
                RESULT_VARIABLE r OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("${out}${err}")
# its own last line, not just an exit code (a smoke without the mode would run its default and pass)
if(NOT r EQUAL 0 OR NOT out MATCHES "data pack OK")
    message(FATAL_ERROR "bliss_smoke --data-pack failed (${r})")
endif()
