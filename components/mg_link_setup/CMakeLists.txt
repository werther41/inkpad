# Muse's portable pairing library, copied unmodified (see docs/muse.md).
idf_component_register(SRCS "src/mg_link_setup.c" "src/mgls_util.c" "src/mg_token_proof.c"
                            "src/crypto/mgls_crypto_builtin.c" "src/crypto/mgls_uecc.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src" "src/crypto")
