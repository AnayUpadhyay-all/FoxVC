local ffi = require("ffi")
ffi.cdef[[
int fox_http_serve(int port, int max_reqs);
]]
local lib = ffi.load("/tmp/fox_bench/libfoxhttp.so")
local port = tonumber(arg[1]) or 18905
local max_reqs = tonumber(arg[2]) or 2000
lib.fox_http_serve(port, max_reqs)
