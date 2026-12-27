package com.minecraft.legacy.vr;

import android.app.NativeActivity;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.provider.OpenableColumns;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.content.Context;
import android.os.Build;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.Toast;
import android.view.WindowInsets;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

public final class VRActivity extends NativeActivity {
    private static final int PICK_WORLD_IMPORT_REQUEST = 4107;
    private static final int KEYBOARD_NONE = 0;
    private static final int KEYBOARD_NICKNAME = 1;
    private static final int KEYBOARD_CHAT = 2;
    private static final int KEYBOARD_PLATFORM = 3;
    private static final String KEYBOARD_TAG = "MinecraftVR_IME";
    private EditText nicknameInput;
    private boolean applyingNativeText;
    private int keyboardMode = KEYBOARD_NONE;
    private int keyboardMaxChars = 1023;
    private int imeRequestGeneration;

    private static native void nativeNicknameChanged(String value, boolean done);
    private static native void nativeTextKeyboardChanged(String value, boolean done);
    private static native void nativePlatformKeyboardChanged(String value, boolean done);
    private static native void nativeSystemImeUnavailable(int mode);
    private static native void nativeKeyboardCancelled(int mode);
    private static native void nativeWorldOpResult(String status);

    @Override
    public void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        nicknameInput = new EditText(this) {
            @Override public boolean onKeyPreIme(int keyCode, KeyEvent event) {
                if (keyCode == KeyEvent.KEYCODE_BACK && event.getAction() == KeyEvent.ACTION_UP &&
                        keyboardMode != KEYBOARD_NONE) {
                    nativeKeyboardCancelled(keyboardMode);
                    hideNicknameKeyboard("");
                    return true;
                }
                return super.onKeyPreIme(keyCode, event);
            }
        };
        nicknameInput.setTextSize(16);
        nicknameInput.setAlpha(0.01f);
        nicknameInput.setOnEditorActionListener((view, actionId, event) -> {
            if (actionId == EditorInfo.IME_ACTION_DONE || actionId == EditorInfo.IME_ACTION_GO ||
                    actionId == EditorInfo.IME_ACTION_SEND) {
                sendKeyboardText(true);
                hideNicknameKeyboard("");
                return true;
            }
            return false;
        });
        nicknameInput.addTextChangedListener(new TextWatcher() {
            @Override public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            @Override public void onTextChanged(CharSequence s, int start, int before, int count) {
                if (!applyingNativeText) sendKeyboardText(false);
            }
            @Override public void afterTextChanged(Editable s) {}
        });
        nicknameInput.setFocusableInTouchMode(true);
        int editorHeight = Math.round(48 * getResources().getDisplayMetrics().density);
        FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, editorHeight, Gravity.BOTTOM | Gravity.START);
        getWindow().addContentView(nicknameInput, params);
    }

    public void showNicknameKeyboard(String initialValue) {
        showKeyboard(initialValue, 63, KEYBOARD_NICKNAME);
    }

    public void showTextKeyboard(String initialValue) {
        showKeyboard(initialValue, 200, KEYBOARD_CHAT);
    }

    public void showTextKeyboard(String initialValue, int maxChars) {
        showKeyboard(initialValue, maxChars, KEYBOARD_CHAT);
    }

    public void showPlatformKeyboard(String initialValue, int maxChars) {
        showKeyboard(initialValue, maxChars, KEYBOARD_PLATFORM);
    }

    private void showKeyboard(String initialValue, int maxChars, int mode) {
        runOnUiThread(() -> {
            keyboardMode = mode;
            keyboardMaxChars = Math.max(1, Math.min(maxChars, 1023));
            boolean multiline = mode == KEYBOARD_PLATFORM && keyboardMaxChars > 200;
            nicknameInput.setSingleLine(!multiline);
            int inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES |
                    InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
            if (multiline) inputType |= InputType.TYPE_TEXT_FLAG_MULTI_LINE;
            nicknameInput.setInputType(inputType);
            nicknameInput.setImeOptions(EditorInfo.IME_ACTION_DONE |
                    EditorInfo.IME_FLAG_NO_FULLSCREEN |
                    EditorInfo.IME_FLAG_NO_EXTRACT_UI |
                    (multiline ? EditorInfo.IME_FLAG_NO_ENTER_ACTION : 0));
            applyingNativeText = true;
            String initial = initialValue == null ? "" : initialValue;
            if (initial.length() > keyboardMaxChars) initial = initial.substring(0, keyboardMaxChars);
            nicknameInput.setFilters(new android.text.InputFilter[]{new android.text.InputFilter.LengthFilter(keyboardMaxChars)});
            nicknameInput.setText(initial);
            nicknameInput.setSelection(nicknameInput.length());
            applyingNativeText = false;
            nicknameInput.setVisibility(View.VISIBLE);
            nicknameInput.requestFocus();
            final int generation = ++imeRequestGeneration;
            nicknameInput.post(() -> requestSystemIme(generation, 0));
        });
    }

    private void requestSystemIme(int generation, int attempt) {
        if (generation != imeRequestGeneration || keyboardMode == KEYBOARD_NONE) return;
        if (!nicknameInput.hasFocus()) nicknameInput.requestFocus();
        if (!nicknameInput.hasWindowFocus() || nicknameInput.getWindowToken() == null) {
            retryImeOrFallback(generation, attempt);
            return;
        }
        InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
        if (imm != null) {
            // Match HorizonCraft-VR's Quest IME sequence: restartInput + SHOW_FORCED
            // so the Horizon OS system keyboard opens reliably during immersive VR.
            imm.restartInput(nicknameInput);
        }
        boolean accepted = imm != null && imm.showSoftInput(nicknameInput, InputMethodManager.SHOW_FORCED);
        if (accepted) {
            if (Build.VERSION.SDK_INT >= 30 && getWindow().getDecorView().getWindowInsetsController() != null)
                getWindow().getDecorView().getWindowInsetsController().show(WindowInsets.Type.ime());
            WindowInsets insets = getWindow().getDecorView().getRootWindowInsets();
            boolean insetVisible = Build.VERSION.SDK_INT >= 30 && insets != null &&
                    insets.isVisible(WindowInsets.Type.ime());
            Log.i(KEYBOARD_TAG, "IME request accepted (SHOW_FORCED) mode=" + keyboardMode + " active=" +
                    (imm != null && imm.isActive(nicknameInput)) + " insetVisible=" + insetVisible);
            return;
        }
        Log.w(KEYBOARD_TAG, "IME request rejected mode=" + keyboardMode + " attempt=" + attempt +
                " focused=" + nicknameInput.hasFocus() + " windowFocused=" + nicknameInput.hasWindowFocus());
        retryImeOrFallback(generation, attempt);
    }

    private void retryImeOrFallback(int generation, int attempt) {
        if (generation != imeRequestGeneration) return;
        if (attempt < 12) {
            nicknameInput.postDelayed(() -> requestSystemIme(generation, attempt + 1), 150);
        } else {
            Log.e(KEYBOARD_TAG, "System IME unavailable mode=" + keyboardMode);
            nativeSystemImeUnavailable(keyboardMode);
        }
    }

    public void hideNicknameKeyboard(String ignored) {
        runOnUiThread(() -> {
            ++imeRequestGeneration;
            InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
            if (imm != null) imm.hideSoftInputFromWindow(nicknameInput.getWindowToken(), 0);
            nicknameInput.clearFocus();
            nicknameInput.setVisibility(View.INVISIBLE);
            keyboardMode = KEYBOARD_NONE;
        });
    }

    private void sendKeyboardText(boolean done) {
        String value = nicknameInput.getText().toString();
        try {
            if (keyboardMode == KEYBOARD_NICKNAME) nativeNicknameChanged(value, done);
            else if (keyboardMode == KEYBOARD_CHAT) nativeTextKeyboardChanged(value, done);
            else if (keyboardMode == KEYBOARD_PLATFORM) nativePlatformKeyboardChanged(value, done);
        } catch (UnsatisfiedLinkError error) {
            // Native library/APK mismatch (stale .so in a running process): drop the edit, do not crash.
            Log.e(KEYBOARD_TAG, "Native text callback missing for mode=" + keyboardMode, error);
        }
    }

    // ---- World import / export --------------------------------------------

    private File savesDir() {
        return new File(getExternalFilesDir(null), "saves");
    }

    public void importWorld(String ignored) {
        runOnUiThread(() -> {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{"application/zip", "application/x-zip-compressed", "application/octet-stream"});
            startActivityForResult(intent, PICK_WORLD_IMPORT_REQUEST);
        });
    }

    public void exportWorld(String ignored) {
        // Runs off the UI thread: zipping a save can take a moment.
        new Thread(this::doExportWorld).start();
    }

    private void doExportWorld() {
        File saves = savesDir();
        File[] worlds = saves.listFiles(File::isDirectory);
        if (worlds == null || worlds.length == 0) {
            postResult("EXPORT FAILED: no world to export");
            return;
        }
        // Export the most recently modified save folder.
        File newest = worlds[0];
        for (File w : worlds) if (w.lastModified() > newest.lastModified()) newest = w;

        // Prefer the public Downloads folder (reachable via a file manager / USB),
        // but fall back to the app's own external dir if that is not writable
        // (scoped storage on Android 11+ without MANAGE_EXTERNAL_STORAGE).
        File downloads = new File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS), "MinecraftLegacyVR");
        File outDir = downloads;
        if (!outDir.exists() && !outDir.mkdirs()) {
            outDir = new File(getExternalFilesDir(null), "exports");
            outDir.mkdirs();
        }
        File zipFile = new File(outDir, newest.getName() + ".zip");
        try (ZipOutputStream zos = new ZipOutputStream(new FileOutputStream(zipFile))) {
            zipDirectory(newest, newest.getName(), zos);
            postResult("EXPORTED: " + zipFile.getAbsolutePath());
        } catch (Exception e) {
            postResult("EXPORT FAILED: " + e.getMessage());
        }
    }

    private void zipDirectory(File dir, String baseName, ZipOutputStream zos) throws Exception {
        File[] children = dir.listFiles();
        if (children == null) return;
        byte[] buffer = new byte[16384];
        for (File child : children) {
            String entryName = baseName + "/" + child.getName();
            if (child.isDirectory()) {
                zipDirectory(child, entryName, zos);
            } else {
                try (FileInputStream in = new FileInputStream(child)) {
                    zos.putNextEntry(new ZipEntry(entryName));
                    int count;
                    while ((count = in.read(buffer)) != -1) zos.write(buffer, 0, count);
                    zos.closeEntry();
                }
            }
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != PICK_WORLD_IMPORT_REQUEST || resultCode != RESULT_OK || data == null || data.getData() == null) return;
        final Uri uri = data.getData();
        new Thread(() -> doImportWorld(uri)).start();
    }

    private void doImportWorld(Uri uri) {
        File saves = savesDir();
        if (!saves.exists() && !saves.mkdirs()) {
            postResult("IMPORT FAILED: cannot open saves folder");
            return;
        }
        // Derive a folder name from the picked file, stripped of its extension.
        String displayName = queryDisplayName(uri);
        String worldName = displayName != null ? displayName : "ImportedWorld";
        int dot = worldName.lastIndexOf('.');
        if (dot > 0) worldName = worldName.substring(0, dot);
        worldName = sanitize(worldName);
        if (worldName.isEmpty()) worldName = "ImportedWorld";

        File target = new File(saves, worldName);
        int suffix = 1;
        while (target.exists()) target = new File(saves, worldName + "_" + (suffix++));
        if (!target.mkdirs()) {
            postResult("IMPORT FAILED: cannot create world folder");
            return;
        }

        int filesWritten = 0;
        try (InputStream raw = getContentResolver().openInputStream(uri);
             ZipInputStream zis = new ZipInputStream(raw)) {
            byte[] buffer = new byte[16384];
            ZipEntry entry;
            String base = target.getName();
            while ((entry = zis.getNextEntry()) != null) {
                String name = entry.getName();
                // Strip a single top-level folder if the archive wraps everything.
                if (!name.contains(base) && name.indexOf('/') > 0 && !name.startsWith("/")) {
                    name = name.substring(name.indexOf('/') + 1);
                }
                if (name.isEmpty()) continue;
                File out = new File(target, name);
                if (!isInside(target, out)) continue; // guard against zip-slip
                if (entry.isDirectory()) {
                    out.mkdirs();
                } else {
                    File parent = out.getParentFile();
                    if (parent != null && !parent.exists()) parent.mkdirs();
                    try (OutputStream os = new FileOutputStream(out)) {
                        int count;
                        while ((count = zis.read(buffer)) != -1) os.write(buffer, 0, count);
                    }
                    filesWritten++;
                }
                zis.closeEntry();
            }
        } catch (Exception e) {
            postResult("IMPORT FAILED: " + e.getMessage());
            return;
        }
        if (filesWritten == 0) {
            postResult("IMPORT FAILED: archive was empty");
        } else {
            postResult("IMPORTED: " + target.getName());
        }
    }

    // Prevents a malicious archive from writing outside the target directory.
    private static boolean isInside(File dir, File file) {
        try {
            String dirPath = dir.getCanonicalPath();
            String filePath = file.getCanonicalPath();
            return filePath.equals(dirPath) || filePath.startsWith(dirPath + File.separator);
        } catch (Exception e) {
            return false;
        }
    }

    private static String sanitize(String name) {
        StringBuilder sb = new StringBuilder();
        for (char c : name.toCharArray()) {
            if (Character.isLetterOrDigit(c) || c == ' ' || c == '_' || c == '-') sb.append(c);
        }
        return sb.toString().trim();
    }

    private String queryDisplayName(Uri uri) {
        try (Cursor cursor = getContentResolver().query(uri, null, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                int index = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (index >= 0) return cursor.getString(index);
            }
        } catch (Exception ignored) {
        }
        return null;
    }

    private void postResult(String status) {
        runOnUiThread(() -> {
            try {
                nativeWorldOpResult(status);
            } catch (Throwable ignored) {
            }
        });
    }
}
