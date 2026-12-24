/* Prints every creative tab of the 1.7.10 jar with what it holds, in order, for tools/make_creative_list.py. Run like End.java (see there), with the en_US.lang of the jar as its argument. */
import java.util.*; import java.lang.reflect.*; import java.io.*;
public class Tabs { public static void main(String[] a)throws Exception{ aji.p(); alb.e(); adb.l();
 final Map<String,rf> icons=new HashMap<String,rf>();
 rg reg=new rg(){ public rf a(final String n){ rf q=icons.get(n); if(q==null){ q=(rf)Proxy.newProxyInstance(Tabs.class.getClassLoader(),new Class[]{rf.class},new InvocationHandler(){ public Object invoke(Object p,Method m,Object[] x){ Class t=m.getReturnType(); if(t==String.class)return n; if(t==int.class)return 16; if(t==float.class){return 0f;} if(m.getName().equals("equals"))return p==x[0]; return null; }}); icons.put(n,q);} return q; }};
 for(int id=0;id<256;id++){aji b=aji.e(id); if(b!=null)b.a(reg);} Set<String> all=new HashSet<String>();
 Map<String,String> L=new HashMap<String,String>(); InputStream in=new FileInputStream(a[0]); BufferedReader r=new BufferedReader(new InputStreamReader(in,"UTF-8")); String l; while((l=r.readLine())!=null){int i=l.indexOf('='); if(i>0)L.put(l.substring(0,i),l.substring(i+1));}
 for(int t=0;t<abt.a.length;t++){ abt tab=abt.a[t]; if(tab==null)continue; List<add> out=new ArrayList<add>(); try{ tab.a(out);}catch(Throwable e){System.out.println("ERR "+t+e);} 
  for(add s:out){ String n=s.b().a(s)+".name"; String nm; try{nm=s.s();}catch(Throwable e){nm=L.get(n);} System.out.println("T|"+t+"|"+adb.b(s.b())+"|"+s.k()+"|"+adb.e.c(s.b())+"|"+nm+"|"+(s.p()?s.q().toString():"")); } }
 Iterator it=adb.e.iterator(); List<add> out=new ArrayList<add>(); while(it.hasNext()){ adb i=(adb)it.next(); if(i!=null&&i.n_()!=null) i.a(i,(abt)null,out);} for(aft e:aft.b) if(e!=null&&e.C!=null) ade.bR.a(e,out);
 for(add s:out){ String nm; try{nm=s.s();}catch(Throwable e){nm="?";} System.out.println("T|5|"+adb.b(s.b())+"|"+s.k()+"|"+adb.e.c(s.b())+"|"+nm+"|"+(s.p()?s.q().toString():"")); } } }
