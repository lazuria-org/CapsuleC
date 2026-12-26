import java.io.*;
import java.lang.reflect.Method;
import java.nio.*;
import java.nio.channels.*;
import java.nio.file.*;
import java.security.MessageDigest;
import java.util.*;
import java.util.concurrent.TimeUnit;
import static java.nio.file.StandardOpenOption.*;
import static java.nio.charset.StandardCharsets.UTF_8;

/** One immutable namespace per compiled oracle. Only isolated, repeatable adapters may share a JVM. */
public final class OracleQueue {
  private final Path root, pending, results;
  private final String id;
  private final Method oracle;
  private static final int LIMIT = 1 << 20;

  private OracleQueue(Path base, String main) throws Exception {
    root = base;
    pending = base.resolve("pending");
    results = base.resolve("results");
    id = Files.readString(base.resolve("identity")).strip();
    oracle = Class.forName(main, false, OracleQueue.class.getClassLoader()).getMethod("main", String[].class);
  }

  private static byte[] read(DataInputStream in, int max) throws IOException {
    int length = Integer.reverseBytes(in.readInt());
    if (length < 0 || length > max) throw new IOException("invalid frame");
    byte[] b = new byte[length];
    in.readFully(b);
    return b;
  }

  private static void write(DataOutputStream out, byte[] b) throws IOException {
    out.writeInt(Integer.reverseBytes(b.length));
    out.write(b);
  }

  private static String key(byte[] bytes) throws Exception {
    return HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256").digest(bytes));
  }

  private String receipt(String question, byte[] answer) throws Exception {
    return root.getFileName().toString() + question + key(answer);
  }

  private static void publish(Path path, byte[] bytes) throws IOException {
    Path tmp = Files.createTempFile(path.getParent(), ".writing-", ".tmp");
    try {
      Files.write(tmp, bytes);
      Files.move(tmp, path, StandardCopyOption.ATOMIC_MOVE);
    } finally { Files.deleteIfExists(tmp); }
  }

  private byte[] result(String k) throws Exception {
    Path file = results.resolve(k);
    if (!Files.exists(file)) return null;
    try (DataInputStream in = new DataInputStream(Files.newInputStream(file))) {
      byte[] b = read(in, LIMIT);
      if (b.length == 0 || !receipt(k, b).equals(in.readUTF()) || in.read() != -1)
        throw new IOException("damaged receipt " + k);
      return b;
    }
  }

  private String submit(byte[] question, int priority) throws Exception {
    if (question.length > 65536) throw new IOException("moment too large");
    String k = key(question);
    if (result(k) != null) return k;
    // Submissions use a brief directory-wide lock. Workers lock individual jobs until publication.
    try (FileChannel c = FileChannel.open(root.resolve("submit.lock"), CREATE, WRITE); FileLock lock = c.lock()) {
      if (Files.exists(results.resolve(k))) return k;
      for (int n = 0; n <= 2; n++) {
        Path prev = pending.resolve(n + k);
        if (Files.exists(prev)) {
          if (n > priority) {
            try { Files.move(prev, pending.resolve(priority + k), StandardCopyOption.ATOMIC_MOVE); }
            catch (NoSuchFileException completed) { if (!Files.exists(results.resolve(k))) throw completed; }
          }
          return k;
        }
      }
      publish(pending.resolve(priority + k), question);
    }
    return k;
  }

  private record Job(Path path, String key, FileChannel lease, byte[] input) {}

  private int process() throws Exception {
    try (var entries = Files.list(pending)) { if (entries.findAny().isEmpty()) return 0; }
    List<Job> jobs = new ArrayList<>();
    Path dir = Files.createTempDirectory("oracle-batch-");
    Path in = dir.resolve("in"), out = dir.resolve("out");
    try {
      try (var files = Files.list(pending)) {
        for (Path p : files.filter(p -> p.getFileName().toString().matches("[012][0-9a-f]{64}")).sorted().toList()) {
          String k = p.getFileName().toString().substring(1);
          FileChannel ch;
          try { ch = FileChannel.open(p, READ, WRITE); }
          catch (NoSuchFileException done) { continue; }
          boolean owned = false;
          try {
            if (ch.tryLock() == null || !Files.exists(p)) continue;
            if (result(k) != null) { Files.deleteIfExists(p); continue; }
            // A second file descriptor closed here could release this process's lock.
            if (ch.size() > 65536) throw new IOException("oversized moment");
            ByteBuffer question = ByteBuffer.allocate((int)ch.size());
            while (question.hasRemaining()) if (ch.read(question) < 0) throw new EOFException();
            byte[] bytes = question.array();
            if (!key(bytes).equals(k)) throw new IOException("question changed");
            jobs.add(new Job(p, k, ch, bytes));
            owned = true;
          } catch (NoSuchFileException promoted) { continue; }
          finally { if (!owned) ch.close(); }
          if (jobs.size() == 256) break;
        }
      }
      if (jobs.isEmpty()) return 0;
      try (DataOutputStream s = new DataOutputStream(Files.newOutputStream(in))) {
        for (Job j : jobs) write(s, j.input);
      }
      oracle.invoke(null, (Object)new String[]{in.toString(), out.toString(), id});
      List<byte[]> answers = new ArrayList<>();
      try (DataInputStream s = new DataInputStream(Files.newInputStream(out))) {
        if (!Arrays.equals(read(s, 4096), identity())) throw new IOException("oracle changed");
        for (Job j : jobs) {
          byte[] answer = read(s, LIMIT);
          if (answer.length == 0) throw new IOException("empty answer");
          answers.add(answer);
        }
        if (s.read() != -1) throw new IOException("trailing answers");
      }
      for (int i = 0; i < jobs.size(); i++) {
        Job j = jobs.get(i);
        byte[] b = answers.get(i);
        var bytes = new ByteArrayOutputStream();
        var data = new DataOutputStream(bytes);
        write(data, b);
        data.writeUTF(receipt(j.key, b));
        publish(results.resolve(j.key), bytes.toByteArray());
        Files.deleteIfExists(j.path);
      }
      return jobs.size();
    } finally {
      for (Job j : jobs) j.lease.close();
      Files.deleteIfExists(in); Files.deleteIfExists(out); Files.deleteIfExists(dir);
    }
  }

  private byte[] identity() { return (id + ", java " + System.getProperty("java.version")).getBytes(UTF_8); }

  private void exchange(Path in, Path out) throws Exception {
    List<String> keys = new ArrayList<>();
    try (DataInputStream stream = new DataInputStream(new BufferedInputStream(Files.newInputStream(in)))) {
      while (stream.available() > 0) keys.add(submit(read(stream, 65536), 1));
    }
    long until = System.nanoTime() + TimeUnit.SECONDS.toNanos(60);
    try (DataOutputStream s = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(out)))) {
      write(s, identity());
      for (String k : keys) {
        byte[] b;
        while ((b = result(k)) == null) {
          if (System.nanoTime() > until) throw new IOException("no response, start a queue worker");
          Thread.sleep(20);
        }
        write(s, b);
      }
    }
  }

  private void execute(String[] a) throws Exception {
    switch (a[2]) {
      case "direct" -> oracle.invoke(null, (Object)new String[]{a[3], a[4], id});
      case "identity" -> System.out.println(new String(identity(), UTF_8));
      case "submit" -> {
        int p = switch (a.length > 4 ? a[4] : "novel") {
          case "suspect" -> 0; case "novel" -> 1; case "sample" -> 2;
          default -> throw new IllegalArgumentException("priority must be suspect, novel or sample");
        };
        try (InputStream f = Files.newInputStream(Path.of(a[3]))) {
          System.out.println(root.getFileName() + "/" + submit(f.readNBytes(65537), p));
        }
      }
      case "get" -> {
        if (!a[3].matches(root.getFileName() + "/[0-9a-f]{64}")) throw new IOException("wrong oracle or ticket");
        byte[] b = result(a[3].substring(65));
        if (b == null) { System.err.println("? pending"); System.exit(2); }
        System.out.write(b); System.out.flush();
      }
      case "exchange" -> exchange(Path.of(a[3]), Path.of(a[4]));
      case "worker" -> {
        int idle = a.length > 3 ? Integer.parseInt(a[3]) : 30;
        if (idle < 0) throw new IllegalArgumentException("negative idle seconds");
        long end = 0;
        int total = 0;
        do {
          int n = process();
          total += n;
          if (n > 0 || end == 0) end = System.nanoTime() + TimeUnit.SECONDS.toNanos(idle);
          if (n == 0 && System.nanoTime() >= end) break;
          if (n == 0) Thread.sleep(50);
        } while (true);
        System.out.println(total + " new answers");
      }
      default -> throw new IllegalArgumentException("submit, get, worker, identity, direct or exchange");
    }
  }

  public static void main(String[] a) {
    try {
      if (a.length < 3) throw new IllegalArgumentException("expected a queue command");
      new OracleQueue(Path.of(a[0]), a[1]).execute(a);
    } catch (Exception e) {
      System.err.println("queue: " + (e.getCause() != null ? e.getCause() : e));
      System.exit(2);
    }
  }
}
