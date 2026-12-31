package io.github.bttfforever.rcreamped;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** The disc's file system in an .iso (2048-byte sectors), read where it is: the checks of launcher/disc_image.cpp. */
final class DiscImage {
    /** Why an image cannot be used, in words for the player. */
    static final class Problem extends Exception {
        Problem(String message) {
            super(message);
        }
    }

    private static final int SECTOR = 2048;
    private static final int LARGEST_FOLDER = 1 << 20;
    private static final int LARGEST_GAME_FILE = 32 << 20;

    private final FileChannel file;
    private final int rootAt, rootSize;

    private static final class Entry {
        int at, size;
        boolean folder;
        String name;
    }

    DiscImage(FileChannel file) throws IOException, Problem {
        this.file = file;
        if (file.size() < 17L * SECTOR) {
            throw new Problem("This file is too small to be a disc image.");
        }
        byte[] head = read(0, 16);
        if (head[0] == 0 && head[1] == -1 && head[2] == -1 && head[10] == -1 && head[11] == 0) {
            throw new Problem("This is a raw .bin image. The phone version needs the .iso form for now.");
        }
        ByteBuffer volume = ByteBuffer.wrap(read(16L * SECTOR, SECTOR)).order(ByteOrder.LITTLE_ENDIAN);
        if (volume.get(0) != 1 || !new String(volume.array(), 1, 5, StandardCharsets.US_ASCII).equals("CD001")) {
            throw new Problem("This file is not a disc image. Please pick the .iso of your RC Revenge Pro disc.");
        }
        rootAt = volume.getInt(156 + 2);
        rootSize = volume.getInt(156 + 10);
        long end = filesEnd();
        if (end > file.size()) {
            throw new Problem("This disc image is incomplete: it holds " + (file.size() >> 20) + " MB, but the disc's files take "
                    + (end >> 20) + " MB. Please copy it from your disc again.");
        }
    }

    private byte[] read(long offset, int size) throws IOException {
        ByteBuffer data = ByteBuffer.allocate(size);
        while (data.hasRemaining()) {
            if (file.read(data, offset + data.position()) <= 0) {
                throw new IOException("the disc image ended early");
            }
        }
        return data.array();
    }

    private ArrayList<Entry> list(int at, int size) throws IOException, Problem {
        if (size < 0 || size > LARGEST_FOLDER || at < 0) {
            throw new Problem("This disc image is damaged.");
        }
        ByteBuffer d = ByteBuffer.wrap(read((long) at * SECTOR, size)).order(ByteOrder.LITTLE_ENDIAN);
        ArrayList<Entry> entries = new ArrayList<>();
        for (int pos = 0; pos + 34 <= size; ) {
            int length = d.get(pos) & 0xff;
            if (length == 0) { // records do not cross sectors
                pos = (pos / SECTOR + 1) * SECTOR;
                continue;
            }
            int nameLength = d.get(pos + 32) & 0xff;
            if (length < 34 || pos + length > size || 33 + nameLength > length) {
                break;
            }
            Entry e = new Entry();
            e.at = d.getInt(pos + 2);
            e.size = d.getInt(pos + 10);
            e.folder = (d.get(pos + 25) & 2) != 0;
            boolean self = nameLength == 1 && d.get(pos + 33) >= 0 && d.get(pos + 33) <= 1; // "." and ".."
            e.name = new String(d.array(), pos + 33, nameLength, StandardCharsets.US_ASCII).split(";")[0].toUpperCase(Locale.ROOT);
            if (!self) {
                entries.add(e);
            }
            pos += length;
        }
        return entries;
    }

    /** Where the last of the disc's files ends, in bytes: a copy that stopped early is shorter. */
    private long filesEnd() throws IOException, Problem {
        long end = 0;
        ArrayList<Entry> folders = new ArrayList<>();
        Entry root = new Entry();
        root.at = rootAt;
        root.size = rootSize;
        folders.add(root);
        for (int i = 0; i < folders.size() && i < 1000; ++i) {
            Entry folder = folders.get(i);
            long folderEnd = (long) folder.at * SECTOR + folder.size;
            end = Math.max(end, folderEnd);
            if (folderEnd > file.size()) {
                continue;
            }
            for (Entry e : list(folder.at, folder.size)) {
                if (e.folder) {
                    folders.add(e);
                } else {
                    end = Math.max(end, (long) e.at * SECTOR + (e.size & 0xffffffffL));
                }
            }
        }
        return end;
    }

    private byte[] readRootFile(String name) throws IOException, Problem {
        for (Entry e : list(rootAt, rootSize)) {
            if (!e.folder && e.name.equals(name) && e.size >= 0 && e.size <= LARGEST_GAME_FILE) {
                return read((long) e.at * SECTOR, e.size);
            }
        }
        return null;
    }

    /** The version this disc is; its game file (checked) goes to gameFile[0]. */
    Release identify(byte[][] gameFile) throws IOException, Problem {
        byte[] start = readRootFile("SYSTEM.CNF");
        Matcher boot = start == null ? null : Pattern.compile("BOOT2\\s*=\\s*cdrom0:\\\\?([^;\\s]+)", Pattern.CASE_INSENSITIVE)
                .matcher(new String(start, StandardCharsets.US_ASCII));
        if (boot == null || !boot.find()) {
            throw new Problem("This is not a PlayStation 2 disc image.");
        }
        String name = boot.group(1).toUpperCase(Locale.ROOT);
        for (Release r : Release.values()) {
            if (!r.elf.equals(name)) {
                continue;
            }
            byte[] elf = readRootFile(name);
            if (elf == null || !sha1(elf).equals(r.sha1)) {
                throw new Problem("This is the " + r.label + " disc of RC Revenge Pro, but its game file is changed or damaged."
                        + " Please use an unmodified copy of your disc.");
            }
            gameFile[0] = elf;
            return r;
        }
        throw new Problem("This disc is another game or version (" + name + "). The game needs RC Revenge Pro, USA (SLUS-20153) or"
                + " Europe (SLES-50077).");
    }

    static String sha1(byte[] data) {
        try {
            StringBuilder hex = new StringBuilder();
            for (byte b : MessageDigest.getInstance("SHA-1").digest(data)) {
                hex.append(String.format(Locale.ROOT, "%02x", b));
            }
            return hex.toString();
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
    }
}
