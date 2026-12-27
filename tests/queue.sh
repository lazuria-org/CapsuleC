#!/bin/bash
# No game files required. Two checkouts, competing JVMs, a stopped JVM and a changed adapter.
set -euo pipefail
cd "$(dirname "$0")/.."
if [ -z "${JAVA_HOME:-}" ] && command -v javac >/dev/null; then export JAVA_HOME=$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")"); fi
test -x "${JAVA_HOME:-}/bin/javac" || { echo '? queue requires JDK 21'; exit 2; }
W=$(mktemp -d /dev/shm/queue-test-XXXXXX)
trap 'rm -rf "$W"' EXIT
export CAPC_JVM_CACHE=$W/cache PROBE=$W CAPC_JVM_TMP=$W
mkdir -p "$W/one/oracle"
echo "main=Answer; name='test oracle'" > "$W/one/oracle/java.sh"
cat > "$W/one/oracle/Answer.java" <<'JAVA'
import java.io.*;
import java.nio.file.*;
import java.nio.charset.StandardCharsets;
public class Answer {
  public static void main(String[] a) throws Exception {
    Path home = Path.of(System.getenv("PROBE"));
    byte[] input = Files.readAllBytes(Path.of(a[0]));
    if (Files.exists(home.resolve("pause"))) {
      Files.writeString(home.resolve("entered"), a[0]);
      Thread.sleep(30000);
    }
    Files.writeString(home.resolve("calls"), new String(input, StandardCharsets.UTF_8), StandardOpenOption.CREATE, StandardOpenOption.APPEND);
    try (var s = new DataOutputStream(Files.newOutputStream(Path.of(a[1])))) {
      byte[] id = (a[2]+", java "+System.getProperty("java.version")).getBytes(StandardCharsets.UTF_8);
      s.writeInt(Integer.reverseBytes(id.length)); s.write(id); s.write(input);
    }
  }
}
JAVA
cp -r "$W/one" "$W/two"
queue() { ./capc queue "$W/one" "$@"; }
printf rare >"$W/a"; printf ordinary >"$W/b"
a=$(queue submit "$W/a" sample)
b=$(queue submit "$W/b" sample)
test "$a" = "$(./capc queue "$W/two" submit "$W/a" suspect)"
touch "$W/pause"
./capc queue "$W/one" worker 0 >"$W/killed" & worker=$!
for i in {1..200}; do test ! -e "$W/entered" || break; sleep .025; done
test -s "$W/entered"
printf '\004\0\0\0rare' >"$W/prefix"
cmp -n8 "$W/prefix" "$(cat "$W/entered")" || { echo 'suspect question did not receive priority'; exit 1; }
kill -KILL "$worker"; wait "$worker" 2>/dev/null || :
if queue get "$a" >/dev/null 2>&1; then exit 1; fi
rm "$W/pause"
queue worker 0 > "$W/run1" & a1=$!
queue worker 0 > "$W/run2" & a2=$!
wait "$a1"; wait "$a2"
test "$(queue get "$a")" = rare && test "$(queue get "$b")" = ordinary || exit 1
test "$(wc -c < "$W/calls")" -eq 20
test "$(queue worker 0)" = '0 new answers'
echo '+ one answer per unique moment, pending jobs survive worker termination'
echo '// source revision' >> "$W/two/oracle/Answer.java"
new=$(./capc queue "$W/two" submit "$W/a")
test "$new" != "$a"
if ./capc queue "$W/two" get "$a" >/dev/null 2>&1; then exit 1; fi
echo '+ cache shared by equivalent checkouts and invalidated on source changes'
printf junk >> "$CAPC_JVM_CACHE/$(dirname "$a")/results/$(basename "$a")"
if queue get "$a" >"$W/damaged" 2>/dev/null; then exit 1; fi
test ! -s "$W/damaged"
echo '+ a damaged receipt cannot answer a question'
printf junk >> "$CAPC_JVM_CACHE/$(dirname "$a")/classes/Answer.class"
if queue identity >/dev/null 2>&1; then exit 1; fi
echo '+ a damaged oracle class cannot identify a new answer'
