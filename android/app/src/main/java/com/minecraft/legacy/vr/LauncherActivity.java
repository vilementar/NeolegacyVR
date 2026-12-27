package com.minecraft.legacy.vr;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.view.Gravity;
import android.graphics.Color;
import android.widget.*;
import java.io.*;
import java.util.*;
import java.util.zip.*;

public final class LauncherActivity extends Activity {
  private static final int PICK = 77;
  private EditText nick;
  private EditText serverAddr;
  private LinearLayout worlds;
  private boolean pl;
  private File root() { return new File(getExternalFilesDir(null), "saves"); }
  private String s(String p, String e) { return pl ? p : e; }
  @Override public void onCreate(Bundle state) {
    super.onCreate(state);
    pl = "pl".equalsIgnoreCase(getResources().getConfiguration().getLocales().get(0).getLanguage());
    LinearLayout box = new LinearLayout(this); box.setOrientation(LinearLayout.VERTICAL);
    box.setPadding(36, 24, 36, 20); box.setGravity(Gravity.CENTER_HORIZONTAL); box.setBackgroundColor(0xff10151d);
    box.addView(text("Minecraft Legacy VR", 26), new LinearLayout.LayoutParams(-1, 54));
    nick = new EditText(this); nick.setSingleLine(true); nick.setHint(s("Nick gracza", "Player name"));
    nick.setText(readNick()); nick.setTextColor(Color.WHITE); nick.setHintTextColor(0xff9aa7b5);
    nick.setImeOptions(android.view.inputmethod.EditorInfo.IME_ACTION_DONE);
    box.addView(nick, new LinearLayout.LayoutParams(-1, 58));
    // Language selector matching native language.cfg ("<XC_LANGUAGE> <XC_LOCALE>")
    String[] langLabels = new String[]{
        "Polski (pl-PL)", "English (en-US)", "English (en-GB)",
        "Deutsch (de-DE)", "Español (es-ES)", "Français (fr-FR)",
        "Italiano (it-IT)", "Português (pt-BR)", "Русский (ru-RU)", "日本語 (ja-JP)"
    };
    int[][] langCodes = new int[][]{
        {0x0B, 26}, {0x01, 36}, {0x01, 35},
        {0x03, 13}, {0x05, 31}, {0x04, 12},
        {0x06, 19}, {0x09, 4},  {0x0C, 37}, {0x02, 20}
    };
    Spinner langSpinner = new Spinner(this);
    ArrayAdapter<String> langAdapter = new ArrayAdapter<>(this, android.R.layout.simple_spinner_item, langLabels);
    langAdapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
    langSpinner.setAdapter(langAdapter);
    int curLangIdx = readLanguageIndex(langCodes);
    langSpinner.setSelection(curLangIdx);
    langSpinner.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
        @Override public void onItemSelected(AdapterView<?> parent, android.view.View view, int pos, long id) {
            if (view instanceof TextView) ((TextView) view).setTextColor(Color.WHITE);
            saveLanguage(langCodes[pos][0], langCodes[pos][1]);
            pl = (langCodes[pos][0] == 0x0B);
        }
        @Override public void onNothingSelected(AdapterView<?> parent) {}
    });
    LinearLayout langRow = new LinearLayout(this);
    langRow.setOrientation(LinearLayout.HORIZONTAL);
    langRow.setGravity(Gravity.CENTER_VERTICAL);
    langRow.addView(text(s("Język: ", "Language: "), 16), new LinearLayout.LayoutParams(-2, -1));
    langRow.addView(langSpinner, new LinearLayout.LayoutParams(0, -1, 1));
    box.addView(langRow, new LinearLayout.LayoutParams(-1, 52));
    Button play = button(s("GRAJ", "PLAY")); play.setOnClickListener(v -> startGame(false)); box.addView(play, new LinearLayout.LayoutParams(-1, 62));
    // Direct Connect row for online / LAN NeoLegacy VR hosts (IP:Port)
    LinearLayout srvRow = new LinearLayout(this);
    srvRow.setOrientation(LinearLayout.HORIZONTAL);
    srvRow.setGravity(Gravity.CENTER_VERTICAL);
    serverAddr = new EditText(this); serverAddr.setSingleLine(true);
    serverAddr.setHint(s("Serwer IP:Port (np. 192.168.1.10:25565)", "Server IP:Port (e.g. 192.168.1.10:25565)"));
    serverAddr.setText(readServerAddr()); serverAddr.setTextColor(Color.WHITE); serverAddr.setHintTextColor(0xff9aa7b5);
    Button connectBtn = button(s("POŁĄCZ", "CONNECT"));
    connectBtn.setOnClickListener(v -> startGame(true));
    srvRow.addView(serverAddr, new LinearLayout.LayoutParams(0, 56, 1));
    srvRow.addView(connectBtn, new LinearLayout.LayoutParams(-2, 56));
    box.addView(srvRow, new LinearLayout.LayoutParams(-1, 58));
    Button imp = button(s("IMPORTUJ ŚWIAT ZIP", "IMPORT WORLD ZIP"));
    imp.setOnClickListener(v -> { Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT); i.addCategory(Intent.CATEGORY_OPENABLE); i.setType("application/zip"); startActivityForResult(i, PICK); }); box.addView(imp);
    Button exp = button(s("EKSPORTUJ OSTATNI ŚWIAT", "EXPORT LATEST WORLD")); exp.setOnClickListener(v -> exportLatestWorld()); box.addView(exp);
    box.addView(text(s("Światy", "Worlds"), 20), new LinearLayout.LayoutParams(-1, 48));
    ScrollView scroll = new ScrollView(this); worlds = new LinearLayout(this); worlds.setOrientation(LinearLayout.VERTICAL); scroll.addView(worlds);
    box.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1)); setContentView(box); refresh();
  }
  @Override protected void onResume() { super.onResume(); if (worlds != null) refresh(); }
  private TextView text(String value, int size) { TextView v = new TextView(this); v.setText(value); v.setTextColor(Color.WHITE); v.setTextSize(size); v.setGravity(Gravity.CENTER_VERTICAL); return v; }
  private Button button(String value) { Button b = new Button(this); b.setText(value); return b; }
  private String readNick() { try (BufferedReader r = new BufferedReader(new FileReader(new File(getExternalFilesDir(null), "launcher.cfg")))) { String n = r.readLine(); return n == null || n.trim().isEmpty() ? "Player" : n.trim(); } catch (Exception ignored) { return "Player"; } }
  private int readLanguageIndex(int[][] langCodes) {
    try (BufferedReader r = new BufferedReader(new FileReader(new File(getExternalFilesDir(null), "language.cfg")))) {
      String line = r.readLine();
      if (line != null) {
        String[] parts = line.trim().split("\\s+");
        if (parts.length >= 2) {
          int l = Integer.parseInt(parts[0]);
          int c = Integer.parseInt(parts[1]);
          for (int i = 0; i < langCodes.length; i++) if (langCodes[i][0] == l && langCodes[i][1] == c) return i;
          for (int i = 0; i < langCodes.length; i++) if (langCodes[i][0] == l) return i;
        }
      }
    } catch (Exception ignored) {}
    return pl ? 0 : 1;
  }
  private void saveLanguage(int lang, int locale) {
    try (FileWriter w = new FileWriter(new File(getExternalFilesDir(null), "language.cfg"))) {
      w.write(lang + " " + locale + "\n");
    } catch (Exception ignored) {}
  }
  private String readServerAddr() { try (BufferedReader r = new BufferedReader(new FileReader(new File(getExternalFilesDir(null), "server.cfg")))) { String a = r.readLine(); return a == null ? "" : a.trim(); } catch (Exception ignored) { return ""; } }
  private void saveServerAddr(boolean connect) {
    File f = new File(getExternalFilesDir(null), "server.cfg");
    String addr = serverAddr == null ? "" : serverAddr.getText().toString().trim();
    if (!connect || addr.isEmpty()) { if (f.exists()) f.delete(); return; }
    try (FileWriter w = new FileWriter(f)) { w.write(addr + "\n"); } catch (Exception ignored) {}
  }
  private void saveNick() { try (FileWriter w = new FileWriter(new File(getExternalFilesDir(null), "launcher.cfg"))) { w.write(nick.getText().toString().trim() + "\n"); } catch (Exception e) { toast(s("Nie udało się zapisać nicku", "Could not save player name")); } }
  private void startGame(boolean connectServer) {
    if (nick.getText().toString().trim().isEmpty()) { nick.setError(s("Wpisz nick", "Enter a player name")); return; }
    if (connectServer && (serverAddr == null || serverAddr.getText().toString().trim().isEmpty())) {
      serverAddr.setError(s("Wpisz IP:Port", "Enter IP:Port")); return;
    }
    saveNick(); saveServerAddr(connectServer);
    startActivity(new Intent(this, VRActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP)); finish();
  }
  private File[] validWorlds() { File[] dirs = root().listFiles(File::isDirectory); if (dirs == null) return new File[0]; ArrayList<File> valid = new ArrayList<>(); for (File d : dirs) { File f = new File(d, "world.dat"); if (f.isFile() && f.length() > 0) valid.add(d); } valid.sort((a,b) -> Long.compare(b.lastModified(), a.lastModified())); return valid.toArray(new File[0]); }
  private void refresh() { worlds.removeAllViews(); File[] a = validWorlds(); if (a.length == 0) worlds.addView(text(s("Brak zapisanych światów", "No saved worlds"), 16)); for (File f : a) worlds.addView(text("• " + f.getName(), 17)); }
  private void exportLatestWorld() { File[] a = validWorlds(); if (a.length == 0) { toast(s("Brak świata do eksportu", "No world to export")); return; } File world = a[0]; new Thread(() -> { File out = new File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS), "MinecraftLegacyVR"); if (!out.exists() && !out.mkdirs()) out = new File(getExternalFilesDir(null), "exports"); if (!out.exists()) out.mkdirs(); File zipFile = new File(out, world.getName() + ".zip"); try (ZipOutputStream zip = new ZipOutputStream(new FileOutputStream(zipFile))) { zipDirectory(world, world.getName(), zip); runOnUiThread(() -> toast(s("Wyeksportowano do ", "Exported to ") + zipFile.getAbsolutePath())); } catch (Exception e) { runOnUiThread(() -> toast("Export failed: " + e.getMessage())); } }).start(); }
  private void zipDirectory(File dir, String base, ZipOutputStream zip) throws IOException { File[] a = dir.listFiles(); if (a == null) throw new IOException("Cannot read world folder"); byte[] b = new byte[16384]; for (File f : a) { String n = base + "/" + f.getName(); if (f.isDirectory()) zipDirectory(f, n, zip); else try (FileInputStream in = new FileInputStream(f)) { zip.putNextEntry(new ZipEntry(n)); int q; while ((q = in.read(b)) != -1) zip.write(b, 0, q); zip.closeEntry(); } } }
  @Override protected void onActivityResult(int request, int result, Intent data) { super.onActivityResult(request, result, data); if (request == PICK && result == RESULT_OK && data != null && data.getData() != null) new Thread(() -> importWorld(data.getData())).start(); }
  private void importWorld(Uri uri) { File saves = root(); saves.mkdirs(); File target = new File(saves, "ImportedWorld"); for (int i=1; target.exists(); i++) target = new File(saves, "ImportedWorld_" + i); File stage = new File(saves, ".import-staging-" + System.currentTimeMillis()); boolean ok = false; try { if (!stage.mkdirs()) throw new IOException("Cannot create staging folder"); byte[] b = new byte[16384]; try (InputStream raw = getContentResolver().openInputStream(uri); ZipInputStream zip = new ZipInputStream(raw)) { ZipEntry e; while ((e=zip.getNextEntry()) != null) { String n=e.getName().replace('\\','/'); while(n.startsWith("./")) n=n.substring(2); if(n.startsWith("/") || n.matches("^[A-Za-z]:.*")) throw new IOException("Invalid archive path"); File o=new File(stage,n); if(!inside(stage,o)) throw new IOException("Invalid archive path"); if(e.isDirectory()) o.mkdirs(); else { File p=o.getParentFile(); if(p!=null)p.mkdirs(); try(OutputStream out=new FileOutputStream(o)){int q;while((q=zip.read(b))!=-1)out.write(b,0,q);} } zip.closeEntry(); } }
    File data=findWorldData(stage); if(data==null||data.length()==0)throw new IOException("Archive has no non-empty world.dat"); File source=data.getParentFile(); if(!source.equals(stage)){File[] a=source.listFiles();if(a==null)throw new IOException("Invalid world archive");for(File f:a)if(!f.renameTo(new File(stage,f.getName())))throw new IOException("Cannot stage world files");deleteTree(source);} if(!stage.renameTo(target))throw new IOException("Cannot install imported world"); ok=true; runOnUiThread(()->{refresh();toast(s("Zaimportowano świat","World imported"));});
  } catch(Exception e){runOnUiThread(()->toast("Import failed: "+e.getMessage()));} finally {if(!ok)deleteTree(stage);} }
  private static File findWorldData(File d){File f=new File(d,"world.dat");if(f.isFile())return f;File[] a=d.listFiles(File::isDirectory);if(a!=null)for(File c:a){File r=findWorldData(c);if(r!=null)return r;}return null;}
  private static boolean inside(File dir,File file)throws IOException{String a=dir.getCanonicalPath(),b=file.getCanonicalPath();return b.equals(a)||b.startsWith(a+File.separator);}
  private static void deleteTree(File f){File[] a=f.listFiles();if(a!=null)for(File c:a)deleteTree(c);f.delete();}
  private void toast(String x){Toast.makeText(this,x,Toast.LENGTH_LONG).show();}
}
