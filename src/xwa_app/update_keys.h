#ifndef XWA_APP_UPDATE_KEYS_H
#define XWA_APP_UPDATE_KEYS_H

/*
 * The public keys that sign OpenXWA's update feeds. Each one is an
 * SLH-DSA-SHA2-192s public key (FIPS 205), written as 96 hexadecimal digits.
 * A key that is "" isn't accepted for any feed.
 *
 * A build can't change its keys once it is installed. A new stable key
 * reaches the players only in a release that the backup key signed.
 *
 * To make a key and print its public key, with OpenSSL 3.5 or later:
 *   openssl genpkey -algorithm SLH-DSA-SHA2-192s -out key.pem
 *   openssl pkey -in key.pem -pubout -outform DER | tail -c 48 | od -An -v -tx1 | tr -d ' \n'
 */

/* Signs the stable feed. Its private key is used by the release job, which
   a maintainer approves. */
#define XWA_UPDATE_KEY_STABLE                                                                                \
	"9fc0c9cb5c1b9e82272bf6cc0133a3044d5c3a22279b5365e177f065682e32d1a9d4bc443b17db02c03092b13ff99132"
/* Signs the development feed. Its private key is used on every push to
   main, without an approval, so a build doesn't accept it for the stable
   feed. */
#define XWA_UPDATE_KEY_DEVELOPMENT                                                                           \
	"5b872d9d0d84b51de9aae047dcd52f9cb4bb19fdeb427fbddf1396a409460ed5dbe9def80203727222b64cc7dccc0f5b"
/* Signs the stable feed when the stable key is lost or leaked. Its private
   key is kept offline. */
#define XWA_UPDATE_KEY_BACKUP                                                                                \
	"2a273a99bc39919ea2f4f99925970fc403ac316ac80184815e72547fb236d3000fbc39de4cffe1d9dc7cff5cb9b82c8b"

#endif
