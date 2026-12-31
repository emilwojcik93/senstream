"""A certificate with dates of our own, by "openssl ca": that also works with an OpenSSL 3.0, where "req" and "x509" take no -not_before."""
import os
import subprocess

CNF = """[ca]
default_ca = a
[a]
database = %s.db
new_certs_dir = .
rand_serial = yes
default_md = sha256
policy = p
unique_subject = no
[p]
commonName = supplied
"""
CA_EXT = "basicConstraints=critical,CA:TRUE\nsubjectKeyIdentifier=hash\n"


def sign(folder, name, ca, start, end, ext):
    """folder/name.csr becomes folder/name.crt, signed by folder/ca.* (ca) or by its own key; ext: the text of its extensions"""
    for suffix, text in ((".cnf", CNF % name), (".ext", ext), (".db", "")):
        with open(os.path.join(folder, name + suffix), "w") as f: f.write(text)
    signer = ["-cert", "ca.crt", "-keyfile", "ca.key"] if ca else ["-selfsign", "-keyfile", name + ".key"]
    subprocess.run(["openssl", "ca", "-batch", "-notext", "-config", name + ".cnf", "-in", name + ".csr", "-out", name + ".crt",
                    "-startdate", start, "-enddate", end, "-extfile", name + ".ext", *signer], cwd=folder, check=True, capture_output=True)
