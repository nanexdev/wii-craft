/*
 * What RenderBlocks of the real 1.7.10 jar draws for glass panes and iron bars, corner by corner, to hold the port's mesh against. Run like End.java (see there).
 *
 * For each block (glass pane, red pane, iron bars), each set of joined sides (west 1, east 2, north 4, south 8) and each case above and below (0 air, 1 the same pane alone, 2 the same pane with the same sides, 3 stone):
 * a line "P block sides above below", then one line per quad: texture name, then x y z u v of its four corners in sixteenths.
 */
import java.lang.reflect.*;
import java.util.*;

public class Pane {
	static class Icon implements rf {
		String n; Icon(String n) { this.n = n; }
		public int a() { return 16; } public int b() { return 16; }
		int id() { return ids.indexOf(n); }
		public float c() { return id(); } public float d() { return id() + 0.5f; }
		public float a(double d) { return (float) (id() + d / 32.0); }
		public float e() { return 0; } public float f() { return 1; }
		public float b(double d) { return (float) (d / 16.0); }
		public String g() { return n; }
	}
	static List<String> ids = new ArrayList<String>();
	static Map<String, aji> world = new HashMap<String, aji>();
	static class W implements ahl {
		public aji a(int x, int y, int z) { aji b = world.get(x + "," + y + "," + z); return b == null ? aji.e(0) : b; }
		public aor o(int x, int y, int z) { return null; }
		public int c(int x, int y, int z, int l) { return 0; }
		public int e(int x, int y, int z) { return a(x, y, z) == aji.e(160) ? 14 : 0; }
		public boolean c(int x, int y, int z) { return a(x, y, z) == aji.e(0); }
		public ahu a(int x, int z) { return null; }
		public int R() { return 256; } public boolean T() { return false; }
		public int e(int x, int y, int z, int side) { return 0; }
	}
	static void ring(aji pane, int y, int sides, int mode) {
		if (mode == 0) return;
		if (mode == 3) { world.put("0," + y + ",0", aji.e(1)); return; }
		world.put("0," + y + ",0", pane);
		if (mode == 2) sides(pane, y, sides);
	}
	static void sides(aji pane, int y, int s) {
		if ((s & 1) != 0) world.put("-1," + y + ",0", pane);
		if ((s & 2) != 0) world.put("1," + y + ",0", pane);
		if ((s & 4) != 0) world.put("0," + y + ",-1", pane);
		if ((s & 8) != 0) world.put("0," + y + ",1", pane);
	}
	public static void main(String[] a) throws Exception {
		aji.p();
		rg reg = new rg() { public rf a(String n) { if (!ids.contains(n)) ids.add(n); return new Icon(n); } };
		for (int id : new int[] { 1, 101, 102, 160 }) aji.e(id).a(reg);
		Field uf = Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe"); uf.setAccessible(true);
		sun.misc.Unsafe u = (sun.misc.Unsafe) uf.get(null);
		Field gf = blm.class.getDeclaredField("q"); Object game = u.allocateInstance(gf.getType());
		Field of = gf.getType().getDeclaredField("u"); of.setAccessible(true); of.set(game, u.allocateInstance(of.getType()));
		Field f = bmh.class.getDeclaredField("f"); f.setAccessible(true);
		List<Field> ints = new ArrayList<Field>();
		for (Field q : bmh.class.getDeclaredFields()) if (q.getType() == int.class && !Modifier.isStatic(q.getModifiers())) { q.setAccessible(true); ints.add(q); }
		Field on = bmh.class.getDeclaredField("x"); on.setAccessible(true);
		for (int id : new int[] { 102, 160, 101 })
			for (int s = 0; s < 16; s++) for (int up = 0; up < 4; up++) for (int down = 0; down < 4; down++) {
				world.clear(); aji pane = aji.e(id); world.put("0,0,0", pane); sides(pane, 0, s); ring(pane, 1, s, up); ring(pane, -1, s, down);
				on.setBoolean(bmh.a, false); bmh.a.b();
				int[] raw = (int[]) f.get(bmh.a); if (raw != null) Arrays.fill(raw, 0x7fc00001);
				blm r = new blm(new W()); Field g = blm.class.getDeclaredField("q"); g.setAccessible(true); g.set(r, game); r.b(pane, 0, 0, 0);
				raw = (int[]) f.get(bmh.a);
				System.out.println("P " + id + " " + s + " " + up + " " + down);
				for (int i = 0; raw != null && i + 32 <= raw.length && raw[i] != 0x7fc00001 && raw[i + 24 + 5] != 0; i += 32) {
					StringBuilder o = new StringBuilder(); String tex = null;
					for (int k = 0; k < 4; k++) { float[] v = new float[5]; for (int j = 0; j < 5; j++) v[j] = Float.intBitsToFloat(raw[i + k * 8 + j]);
						int t = (int) Math.floor((v[3] + (k > 1 ? 0 : 0)) + 1e-5); tex = ids.get(t);
						o.append(String.format(Locale.ROOT, " %.2f %.2f %.2f %.2f %.2f", v[0] * 16, v[1] * 16, v[2] * 16, (v[3] - t) * 32, v[4] * 16)); if (k < 3) o.append(" |"); }
					System.out.println(tex + o + String.format(" # %08x %08x %08x %08x", raw[i + 5], raw[i + 13], raw[i + 21], raw[i + 29]));
				}
				if (raw != null) Arrays.fill(raw, 0);
			}
	}
}
