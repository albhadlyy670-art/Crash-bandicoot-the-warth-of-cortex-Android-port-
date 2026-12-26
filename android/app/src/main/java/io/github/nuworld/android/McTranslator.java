package io.github.nuworld.android;

import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;
import java.util.zip.ZipOutputStream;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.ClassWriter;
import org.objectweb.asm.commons.ClassRemapper;
import org.objectweb.asm.commons.Remapper;

/**
 * Makes one jar from the user's 1.8.9.jar (its names translated with joined.srg) and the libraries it
 * needs. Plain Java, no Android, so it can be tried on a computer.
 */
final class McTranslator extends Remapper {
    private final Map<String, String> classes = new HashMap<>();
    private final Map<String, String> fields = new HashMap<>();
    private final Map<String, String> methods = new HashMap<>();
    private final Map<String, String[]> parents = new HashMap<>();

    static void translate(File game, File srg, List<File> libraries, File extra, File out) throws IOException {
        McTranslator names = new McTranslator();
        names.read(srg);
        Set<String> done = new HashSet<>();
        try (ZipOutputStream zip = new ZipOutputStream(new FileOutputStream(out))) {
            try (ZipFile jar = new ZipFile(game)) {
                for (Enumeration<? extends ZipEntry> e = jar.entries(); e.hasMoreElements(); ) {
                    ZipEntry entry = e.nextElement();
                    if (entry.getName().endsWith(".class")) {
                        ClassReader reader = new ClassReader(bytes(jar, entry));
                        List<String> up = new ArrayList<>();
                        if (reader.getSuperName() != null) up.add(reader.getSuperName());
                        for (String i : reader.getInterfaces()) up.add(i);
                        names.parents.put(reader.getClassName(), up.toArray(new String[0]));
                    }
                }
                for (Enumeration<? extends ZipEntry> e = jar.entries(); e.hasMoreElements(); ) {
                    ZipEntry entry = e.nextElement();
                    if (entry.getName().endsWith(".class")) {
                        ClassReader reader = new ClassReader(bytes(jar, entry));
                        ClassWriter writer = new ClassWriter(0);
                        reader.accept(new ClassRemapper(writer, names), ClassReader.EXPAND_FRAMES);
                        put(zip, done, names.map(reader.getClassName()) + ".class", writer.toByteArray());
                    } else if (entry.getName().equals("assets/minecraft/lang/en_US.lang")) {
                        put(zip, done, entry.getName(), bytes(jar, entry));
                    }
                }
            }
            List<File> rest = new ArrayList<>(libraries);
            rest.add(extra);
            for (File library : rest) {
                try (ZipFile jar = new ZipFile(library)) {
                    for (Enumeration<? extends ZipEntry> e = jar.entries(); e.hasMoreElements(); ) {
                        ZipEntry entry = e.nextElement();
                        String name = entry.getName();
                        if (name.endsWith(".class") && !name.startsWith("META-INF/") && !name.endsWith("module-info.class")) {
                            put(zip, done, name, bytes(jar, entry));
                        }
                    }
                }
            }
        }
    }

    private static void put(ZipOutputStream zip, Set<String> done, String name, byte[] data) throws IOException {
        if (done.add(name)) {
            zip.putNextEntry(new ZipEntry(name));
            zip.write(data);
            zip.closeEntry();
        }
    }

    private static byte[] bytes(ZipFile zip, ZipEntry entry) throws IOException {
        try (InputStream in = zip.getInputStream(entry)) {
            ByteArrayOutputStream all = new ByteArrayOutputStream();
            byte[] buffer = new byte[16384];
            for (int n; (n = in.read(buffer)) > 0; ) all.write(buffer, 0, n);
            return all.toByteArray();
        }
    }

    private void read(File srg) throws IOException {
        try (BufferedReader in = new BufferedReader(new FileReader(srg))) {
            for (String line; (line = in.readLine()) != null; ) {
                String[] f = line.split(" ");
                if (f[0].equals("CL:")) classes.put(f[1], f[2]);
                else if (f[0].equals("FD:")) fields.put(f[1], last(f[2]));
                else if (f[0].equals("MD:")) methods.put(f[1] + f[2], last(f[3]));
            }
        }
        if (classes.isEmpty()) throw new IOException("joined.srg has no class names");
    }

    private static String last(String path) {
        return path.substring(path.lastIndexOf('/') + 1);
    }

    /* A member may be listed under a parent class. */
    private String find(Map<String, String> map, String owner, String key) {
        String found = map.get(owner + "/" + key);
        String[] up = parents.get(owner);
        for (int i = 0; found == null && up != null && i < up.length; i++) found = find(map, up[i], key);
        return found;
    }

    @Override
    public String map(String name) {
        String found = classes.get(name);
        return found == null ? name : found;
    }

    @Override
    public String mapMethodName(String owner, String name, String descriptor) {
        String found = name.startsWith("<") ? null : find(methods, owner, name + descriptor);
        return found == null ? name : found;
    }

    @Override
    public String mapFieldName(String owner, String name, String descriptor) {
        String found = find(fields, owner, name);
        return found == null ? name : found;
    }
}
