/*
 * The End as the real 1.7.10 jar makes it, to hold the port's terrain against.
 *
 *   javac -cp 1.7.10.jar:<its libraries> End.java
 *   java -Xmx600m -cp 1.7.10.jar:<its libraries>:. End <seed> [chunks each way, 10]
 *
 * Writes end_<seed>.bin: for each chunk, x then z from -n to n - 1, 32768 block ids by x, z, y (index x << 11 | z << 7 | y), heights as in the
 * game, before the pillars, whose places the game draws from a stream of no fixed seed. Also prints how far the island reaches.
 * The class names are the obfuscated ones: ara ChunkProviderEnd, aji Block, aqr WorldProviderEnd, ahb World, ahu BiomeGenBase.
 */
import java.io.*;
import java.lang.reflect.*;
import java.util.*;

public class End {
	static class W extends ahb {
		W() { super((azc) null, "", (aqo) null, (ahj) null, (qi) null); }
		protected apu j() { return null; }
		protected int p() { return 10; }
		public sa a(int i) { return null; }
	}

	public static void main(String[] a) throws Exception {
		long seed = Long.parseLong(a[0]);
		int n = a.length > 1 ? Integer.parseInt(a[1]) : 10, low = 999, high = -1, chunks = 0, cells = 0, reach = 0;
		aji.p();
		Field uf = Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");
		uf.setAccessible(true);
		sun.misc.Unsafe u = (sun.misc.Unsafe) uf.get(null);
		W w = (W) u.allocateInstance(W.class);
		ara end = new ara(w, seed);
		ahu[] biomes = new ahu[256];
		OutputStream out = new BufferedOutputStream(new FileOutputStream("end_" + seed + ".bin"));
		for (int cx = -n; cx < n; cx++)
			for (int cz = -n; cz < n; cz++) {
				aji[] blocks = new aji[32768];
				byte[] ids = new byte[32768];
				boolean any = false;
				end.a(cx, cz, blocks, biomes);
				end.b(cx, cz, blocks, biomes);
				for (int i = 0; i < 32768; i++) {
					if (blocks[i] == null) continue;
					ids[i] = (byte) aji.b(blocks[i]);
					if (ids[i] == 0) continue;
					any = true;
					cells++;
					low = Math.min(low, i & 127);
					high = Math.max(high, i & 127);
					int x = cx * 16 + (i >> 11), z = cz * 16 + (i >> 7 & 15);
					reach = Math.max(reach, (int) Math.sqrt((double) x * x + z * z));
				}
				if (any) chunks++;
				out.write(ids);
			}
		out.close();
		System.out.println("seed " + seed + ": " + chunks + " chunks hold land, " + cells + " blocks, heights " + low + " to " + high + ", farthest " + reach + " blocks out");
	}
}
