#ifndef _RXVERSION_H_
#define _RXVERSION_H_

/*
 * The version of the RDBSS interface that these headers describe.
 *
 * RDBSS changed the prototypes of its functions in NT 6.0, but it is not part
 * of the kernel interface: it is code that is linked to each redirector. The
 * one of ReactOS (rdbsslib and rxce) implements the interface of NT 5.2, so
 * this does not follow _WIN32_WINNT.
 */
#define RDBSS_INTERFACE_VERSION 0x0502

#endif /* _RXVERSION_H_ */
