package net.roboneers.keysigndemo;

import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;

import java.security.KeyPairGenerator;
import java.security.KeyStore;
import java.security.PrivateKey;
import java.security.PublicKey;
import java.security.Signature;
import java.security.cert.Certificate;

// Talks to the Android Keystore for the C++ AndroidKeystoreBackend. The private
// key is generated inside secure hardware (TEE, or StrongBox when present) and
// cannot be exported, which is the copy protection. Only the public key and
// signatures come back out.
//
// This file must sit in the app's Android package source set
// (QT_ANDROID_PACKAGE_SOURCE_DIR -> src/net/roboneers/keysigndemo/).
public final class KeySignDemoKeystore {

    private static final String STORE = "AndroidKeyStore";

    private KeySignDemoKeystore() {}

    // True if the Android Keystore can be opened on this device.
    public static boolean available() {
        try {
            KeyStore ks = KeyStore.getInstance(STORE);
            ks.load(null);
            return true;
        } catch (Exception e) {
            return false;
        }
    }

    // Create a fresh RSA-2048 signing key under the alias, in secure hardware.
    public static boolean createKey(String alias) {
        try {
            KeyPairGenerator kpg = KeyPairGenerator.getInstance(
                    KeyProperties.KEY_ALGORITHM_RSA, STORE);
            KeyGenParameterSpec spec = new KeyGenParameterSpec.Builder(
                    alias, KeyProperties.PURPOSE_SIGN)
                    .setKeySize(2048)
                    .setDigests(KeyProperties.DIGEST_SHA256)
                    .setSignaturePaddings(KeyProperties.SIGNATURE_PADDING_RSA_PKCS1)
                    // To require the StrongBox secure element where available,
                    // add: .setIsStrongBoxBacked(true)  (catch StrongBox errors
                    // and retry without it on devices that lack one).
                    .build();
            kpg.initialize(spec);
            kpg.generateKeyPair();
            return true;
        } catch (Exception e) {
            return false;
        }
    }

    // True if a key with this alias already exists.
    public static boolean hasKey(String alias) {
        try {
            KeyStore ks = KeyStore.getInstance(STORE);
            ks.load(null);
            return ks.containsAlias(alias);
        } catch (Exception e) {
            return false;
        }
    }

    // The alias's public key as a PEM (X.509 SubjectPublicKeyInfo), or "".
    public static String publicKeyPem(String alias) {
        try {
            KeyStore ks = KeyStore.getInstance(STORE);
            ks.load(null);
            Certificate cert = ks.getCertificate(alias);
            if (cert == null) {
                return "";
            }
            PublicKey pub = cert.getPublicKey();
            String b64 = Base64.encodeToString(pub.getEncoded(), Base64.NO_WRAP);
            StringBuilder sb = new StringBuilder();
            sb.append("-----BEGIN PUBLIC KEY-----\n");
            for (int i = 0; i < b64.length(); i += 64) {
                sb.append(b64, i, Math.min(i + 64, b64.length())).append('\n');
            }
            sb.append("-----END PUBLIC KEY-----\n");
            return sb.toString();
        } catch (Exception e) {
            return "";
        }
    }

    // Sign the data with SHA256withRSA (hash + PKCS#1 v1.5). Returns null on error.
    public static byte[] sign(String alias, byte[] data) {
        try {
            KeyStore ks = KeyStore.getInstance(STORE);
            ks.load(null);
            PrivateKey key = (PrivateKey) ks.getKey(alias, null);
            if (key == null) {
                return null;
            }
            Signature s = Signature.getInstance("SHA256withRSA");
            s.initSign(key);
            s.update(data);
            return s.sign();
        } catch (Exception e) {
            return null;
        }
    }

    // Remove the key from the keystore.
    public static boolean deleteKey(String alias) {
        try {
            KeyStore ks = KeyStore.getInstance(STORE);
            ks.load(null);
            ks.deleteEntry(alias);
            return true;
        } catch (Exception e) {
            return false;
        }
    }
}
