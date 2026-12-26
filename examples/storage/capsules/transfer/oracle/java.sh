# Only the user's local server artifact is an oracle. Never download or redistribute it.
main=ChestOracle
classpath=$WORLDLINE2/local/artifacts/minecraft-b1.7.3-server.jar
jar=033a127e4a25a60b038f15369c89305a3d53752242a1cff11ae964954e79ba4d
test -r "$classpath" || exit 3
test "$(sha256sum < "$classpath" | cut -d' ' -f1)" = "$jar" || { echo 'unexpected server build' >&2; exit 2; }
name="chest b1.7.3, jar sha256 $jar"
