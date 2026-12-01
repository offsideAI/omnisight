#!/bin/sh
# Compile every shader entry point with glslang's HLSL front end.
#
# This is not the compiler that ships the shaders (that is dxc, from the GDK),
# but it is an independent HLSL implementation that runs on any machine, and it
# catches syntax errors, type errors and undeclared names before a Windows
# build does. Usage: check_shaders.sh <glslang> <shaders-directory>
set -u
GLSLANG="$1"
DIR="$2"
status=0
for shader in background globe lines sprites grade ui; do
  for pair in vert:VSMain frag:PSMain; do
    stage=${pair%%:*}
    entry=${pair##*:}
    if out=$("$GLSLANG" -D -V -S "$stage" -e "$entry" -I"$DIR" -o /dev/null "$DIR/$shader.hlsl" 2>&1); then
      echo "ok    $shader.hlsl $entry"
    else
      echo "FAIL  $shader.hlsl $entry"
      echo "$out"
      status=1
    fi
  done
done
# Prove the checker can fail: a shader with a type error must be rejected.
bad=$(mktemp)
printf 'float4 PSMain() : SV_Target { float3 c = undefinedName; return c; }\n' > "$bad.hlsl"
if "$GLSLANG" -D -V -S frag -e PSMain -o /dev/null "$bad.hlsl" > /dev/null 2>&1; then
  echo "FAIL  the compiler accepted a deliberately broken shader"
  status=1
else
  echo "ok    a deliberately broken shader is rejected"
fi
rm -f "$bad" "$bad.hlsl"
exit $status
