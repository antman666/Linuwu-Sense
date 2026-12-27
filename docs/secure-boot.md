# Secure Boot and DKMS module signing

Linuwu-Sense is installed and rebuilt through DKMS. Do not sign the module in
this repository's Makefile: DKMS builds a separate copy of the source for each
target kernel and must sign the resulting module as part of its own build
workflow.

DKMS supports module signing through the system-wide
`/etc/dkms/framework.conf` configuration. Current DKMS releases generate a
self-signed key and certificate under `/var/lib/dkms` by default. An existing
key pair can be selected by setting `mok_signing_key` and `mok_certificate` in
that file. The key must remain private and must not be included in this source
tree or in a binary/source package.

Example using an administrator-managed key pair:

```bash
mok_signing_key="/path/to/private-key"
mok_certificate="/path/to/public-certificate"
```

After configuring signing, enroll the corresponding public certificate using
the Secure Boot key-enrollment mechanism supported by the distribution and
boot chain. For shim-based systems this is commonly done with `mokutil`; other
boot chains may use a different enrollment procedure.

The certificate trusted by the firmware/boot chain must match the certificate
DKMS uses to sign the module. A successful DKMS build alone does not enroll a
key or make an untrusted module loadable while signature enforcement is active.
