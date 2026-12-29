/* lrg-virtual-internet.c - an internet with routers, for tests
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Networks are numbered by the router they are behind; 0 is the internet.
 * What is sent leaves through its routers at once, each putting its own
 * address on it, until it is in a network where the destination lives. It
 * arrives later, and only then does a router there look whether it is to be
 * let in: that is what hole punching depends on.
 */

#include "config.h"

#include "lrg-virtual-internet.h"
#include "../core/lrg-random-stream.h"

#include <string.h>

#define FIRST_PORT        (40000u)
#define MOST_HOPS         (8u)        /* routers behind routers */
#define MOST_WAITING      (4096u)     /* in one socket, as in a system's buffer */

G_DEFINE_ENUM_TYPE (LrgRouterRule, lrg_router_rule,
                    G_DEFINE_ENUM_VALUE (LRG_ROUTER_RULE_ANY, "any"),
                    G_DEFINE_ENUM_VALUE (LRG_ROUTER_RULE_ADDRESS, "address"),
                    G_DEFINE_ENUM_VALUE (LRG_ROUTER_RULE_PORT, "port"))

/* One who was sent something, and since when */
typedef struct
{
	GInetSocketAddress *address;
	gdouble             at;
} Contact;

typedef struct
{
	GInetSocketAddress *inside;
	GInetSocketAddress *target;    /* what the mapping is for; NULL: everybody */
	guint16             port;      /* outside */
	gdouble             used;
	GArray             *contacts;  /* Contact */
} Mapping;

typedef struct
{
	guint          behind;
	GInetAddress  *address;
	LrgRouterRule  mapping;
	LrgRouterRule  filtering;
	gboolean       hairpin;
	gdouble        timeout;
	guint16        next_port;
	GPtrArray     *mappings;
} Router;

typedef struct
{
	gdouble             at;
	guint64             number;
	guint               network;   /* where it arrives */
	guint               left;      /* the router it came out of last, 0: none */
	GInetSocketAddress *from;
	GInetSocketAddress *to;
	GBytes             *data;
} Flight;

typedef struct
{
	guint64 out[2];                /* datagrams, bytes */
	guint64 in[2];
	gboolean cut;
} Line;

#define TYPE_VIRTUAL_SOCKET (virtual_socket_get_type ())
G_DECLARE_FINAL_TYPE (VirtualSocket, virtual_socket, VIRTUAL, SOCKET, GObject)

struct _LrgVirtualInternet
{
	GObject          parent_instance;

	LrgRandomStream *random;
	gdouble          now;
	gdouble          latency;
	gdouble          jitter;
	gdouble          loss;
	guint64          sent;
	GPtrArray       *routers;      /* Router; number is index + 1 */
	GPtrArray       *sockets;      /* VirtualSocket, not owned */
	GPtrArray       *flights;      /* Flight */
	GHashTable      *lines;        /* address (gchar) -> Line */
};

struct _VirtualSocket
{
	GObject             parent_instance;

	LrgVirtualInternet *net;
	guint               network;
	GInetSocketAddress *address;
	GQueue              waiting;   /* Flight */
};

static void virtual_socket_iface_init (LrgDatagramSocketInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (VirtualSocket, virtual_socket, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DATAGRAM_SOCKET, virtual_socket_iface_init))
G_DEFINE_FINAL_TYPE (LrgVirtualInternet, lrg_virtual_internet, G_TYPE_OBJECT)

static void
contact_clear (Contact *contact)
{
	g_clear_object (&contact->address);
}

static void
mapping_free (Mapping *mapping)
{
	g_clear_object (&mapping->inside);
	g_clear_object (&mapping->target);
	g_clear_pointer (&mapping->contacts, g_array_unref);
	g_free (mapping);
}

static void
router_free (Router *router)
{
	g_clear_object (&router->address);
	g_clear_pointer (&router->mappings, g_ptr_array_unref);
	g_free (router);
}

static void
flight_free (Flight *flight)
{
	g_clear_object (&flight->from);
	g_clear_object (&flight->to);
	g_clear_pointer (&flight->data, g_bytes_unref);
	g_free (flight);
}

static void
lrg_virtual_internet_finalize (GObject *object)
{
	LrgVirtualInternet *self = LRG_VIRTUAL_INTERNET (object);

	g_clear_object (&self->random);
	g_clear_pointer (&self->routers, g_ptr_array_unref);
	g_clear_pointer (&self->sockets, g_ptr_array_unref);
	g_clear_pointer (&self->flights, g_ptr_array_unref);
	g_clear_pointer (&self->lines, g_hash_table_unref);

	G_OBJECT_CLASS (lrg_virtual_internet_parent_class)->finalize (object);
}

static void
lrg_virtual_internet_class_init (LrgVirtualInternetClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_virtual_internet_finalize;
}

static void
lrg_virtual_internet_init (LrgVirtualInternet *self)
{
	self->latency = 0.02;
	self->routers = g_ptr_array_new_with_free_func ((GDestroyNotify) router_free);
	self->sockets = g_ptr_array_new ();
	self->flights = g_ptr_array_new_with_free_func ((GDestroyNotify) flight_free);
	self->lines = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
}

LrgVirtualInternet *
lrg_virtual_internet_new (guint64 seed)
{
	LrgVirtualInternet *self = g_object_new (LRG_TYPE_VIRTUAL_INTERNET, NULL);

	self->random = lrg_random_stream_new (seed, 0x6e6174);
	return self;
}

void
lrg_virtual_internet_set_latency (LrgVirtualInternet *self,
                                  gdouble             latency,
                                  gdouble             jitter)
{
	g_return_if_fail (LRG_IS_VIRTUAL_INTERNET (self));
	g_return_if_fail (latency >= 0.0 && jitter >= 0.0);

	self->latency = latency;
	self->jitter = jitter;
}

void
lrg_virtual_internet_set_loss (LrgVirtualInternet *self,
                               gdouble             loss)
{
	g_return_if_fail (LRG_IS_VIRTUAL_INTERNET (self));
	g_return_if_fail (loss >= 0.0 && loss <= 1.0);

	self->loss = loss;
}

gdouble
lrg_virtual_internet_get_time (LrgVirtualInternet *self)
{
	g_return_val_if_fail (LRG_IS_VIRTUAL_INTERNET (self), 0.0);

	return self->now;
}

/* ==========================================================================
 * Who is where
 * ========================================================================== */

static Router *
get_router (LrgVirtualInternet *self,
            guint               number)
{
	return number == 0 || number > self->routers->len ? NULL : g_ptr_array_index (self->routers, number - 1);
}

static gboolean
same (GInetSocketAddress *a,
      GInetSocketAddress *b)
{
	return g_inet_socket_address_get_port (a) == g_inet_socket_address_get_port (b) &&
	       g_inet_address_equal (g_inet_socket_address_get_address (a), g_inet_socket_address_get_address (b));
}

static GInetSocketAddress *
make_address (GInetAddress *address,
              guint16       port)
{
	return G_INET_SOCKET_ADDRESS (g_inet_socket_address_new (address, port));
}

/* The router that has @address in @network; 0 for none */
static guint
find_router (LrgVirtualInternet *self,
             guint               network,
             GInetAddress       *address)
{
	guint i;

	for (i = 0; i < self->routers->len; i++)
	{
		const Router *router = g_ptr_array_index (self->routers, i);

		if (router->behind == network && g_inet_address_equal (router->address, address))
			return i + 1;
	}
	return 0;
}

static gboolean
lives_in (LrgVirtualInternet *self,
          guint               network,
          GInetAddress       *address)
{
	guint i;

	if (find_router (self, network, address) != 0)
		return TRUE;
	for (i = 0; i < self->sockets->len; i++)
	{
		const VirtualSocket *socket = g_ptr_array_index (self->sockets, i);

		if (socket->network == network &&
		    g_inet_address_equal (g_inet_socket_address_get_address (socket->address), address))
			return TRUE;
	}
	return FALSE;
}

/* The line of a public address, where traffic is counted */
static Line *
get_line (LrgVirtualInternet *self,
          GInetAddress       *address)
{
	g_autofree gchar *name = g_inet_address_to_string (address);
	Line             *line = g_hash_table_lookup (self->lines, name);

	if (line == NULL)
	{
		line = g_new0 (Line, 1);
		g_hash_table_insert (self->lines, g_steal_pointer (&name), line);
	}
	return line;
}

guint
lrg_virtual_internet_add_router (LrgVirtualInternet *self,
                                 guint               behind,
                                 const gchar        *address,
                                 LrgRouterRule       mapping,
                                 LrgRouterRule       filtering)
{
	g_autoptr(GInetAddress)  inet = NULL;
	Router                  *router;

	g_return_val_if_fail (LRG_IS_VIRTUAL_INTERNET (self), 0);
	g_return_val_if_fail (address != NULL, 0);

	inet = g_inet_address_new_from_string (address);
	if (inet == NULL || lives_in (self, behind, inet) || (behind != 0 && get_router (self, behind) == NULL))
		return 0;
	router = g_new0 (Router, 1);
	router->behind = behind;
	router->address = g_steal_pointer (&inet);
	router->mapping = mapping;
	router->filtering = filtering;
	router->timeout = 30.0;
	router->next_port = FIRST_PORT;
	router->mappings = g_ptr_array_new_with_free_func ((GDestroyNotify) mapping_free);
	g_ptr_array_add (self->routers, router);
	return self->routers->len;
}

void
lrg_virtual_internet_set_router_hairpin (LrgVirtualInternet *self,
                                         guint               router,
                                         gboolean            hairpin)
{
	g_return_if_fail (LRG_IS_VIRTUAL_INTERNET (self));
	g_return_if_fail (get_router (self, router) != NULL);

	get_router (self, router)->hairpin = hairpin != FALSE;
}

void
lrg_virtual_internet_set_router_timeout (LrgVirtualInternet *self,
                                         guint               router,
                                         gdouble             seconds)
{
	g_return_if_fail (LRG_IS_VIRTUAL_INTERNET (self));
	g_return_if_fail (get_router (self, router) != NULL);
	g_return_if_fail (seconds > 0.0);

	get_router (self, router)->timeout = seconds;
}

gboolean
lrg_virtual_internet_restart_router (LrgVirtualInternet *self,
                                     guint               router,
                                     const gchar        *address)
{
	Router *state;

	g_return_val_if_fail (LRG_IS_VIRTUAL_INTERNET (self), FALSE);

	state = get_router (self, router);
	if (state == NULL)
		return FALSE;
	if (address != NULL)
	{
		g_autoptr(GInetAddress) inet = g_inet_address_new_from_string (address);

		if (inet == NULL ||
		    (!g_inet_address_equal (inet, state->address) && lives_in (self, state->behind, inet)))
			return FALSE;
		g_set_object (&state->address, inet);
	}
	g_ptr_array_set_size (state->mappings, 0);
	/* a restarted one begins elsewhere, or the old ports would come back by luck */
	state->next_port = (guint16) (state->next_port + 1000u);
	return TRUE;
}

void
lrg_virtual_internet_set_reachable (LrgVirtualInternet *self,
                                    const gchar        *address,
                                    gboolean            reachable)
{
	g_autoptr(GInetAddress) inet = NULL;

	g_return_if_fail (LRG_IS_VIRTUAL_INTERNET (self));
	g_return_if_fail (address != NULL);

	inet = g_inet_address_new_from_string (address);
	g_return_if_fail (inet != NULL);
	get_line (self, inet)->cut = !reachable;
}

void
lrg_virtual_internet_get_traffic (LrgVirtualInternet *self,
                                  const gchar        *address,
                                  guint64            *datagrams_out,
                                  guint64            *bytes_out,
                                  guint64            *datagrams_in,
                                  guint64            *bytes_in)
{
	g_autoptr(GInetAddress) inet = NULL;
	const Line             *line;

	g_return_if_fail (LRG_IS_VIRTUAL_INTERNET (self));
	g_return_if_fail (address != NULL);

	inet = g_inet_address_new_from_string (address);
	g_return_if_fail (inet != NULL);
	line = get_line (self, inet);
	if (datagrams_out != NULL)
		*datagrams_out = line->out[0];
	if (bytes_out != NULL)
		*bytes_out = line->out[1];
	if (datagrams_in != NULL)
		*datagrams_in = line->in[0];
	if (bytes_in != NULL)
		*bytes_in = line->in[1];
}

/* ==========================================================================
 * Routers
 * ========================================================================== */

/* Whether @a counts as @b under @rule */
static gboolean
matches (LrgRouterRule       rule,
         GInetSocketAddress *a,
         GInetSocketAddress *b)
{
	if (rule == LRG_ROUTER_RULE_ANY)
		return TRUE;
	if (rule == LRG_ROUTER_RULE_PORT)
		return same (a, b);
	return g_inet_address_equal (g_inet_socket_address_get_address (a), g_inet_socket_address_get_address (b));
}

static gboolean
port_is_free (const Router *router,
              guint16       port)
{
	guint i;

	for (i = 0; i < router->mappings->len; i++)
		if (((const Mapping *) g_ptr_array_index (router->mappings, i))->port == port)
			return FALSE;
	return TRUE;
}

static void
forget_old (LrgVirtualInternet *self,
            Router             *router)
{
	guint i;
	guint k;

	for (i = router->mappings->len; i > 0; i--)
	{
		Mapping *mapping = g_ptr_array_index (router->mappings, i - 1);

		if (self->now - mapping->used > router->timeout)
		{
			g_ptr_array_remove_index (router->mappings, i - 1);
			continue;
		}
		for (k = mapping->contacts->len; k > 0; k--)
			if (self->now - g_array_index (mapping->contacts, Contact, k - 1).at > router->timeout)
				g_array_remove_index_fast (mapping->contacts, k - 1);
	}
}

/* What @from is outside of the router when it sends to @to */
static GInetSocketAddress *
go_out (LrgVirtualInternet *self,
        Router             *router,
        GInetSocketAddress *from,
        GInetSocketAddress *to)
{
	Mapping *mapping = NULL;
	Contact  contact;
	guint    i;

	forget_old (self, router);
	for (i = 0; i < router->mappings->len && mapping == NULL; i++)
	{
		Mapping *known = g_ptr_array_index (router->mappings, i);

		if (same (known->inside, from) && (known->target == NULL || matches (router->mapping, known->target, to)))
			mapping = known;
	}
	if (mapping == NULL)
	{
		mapping = g_new0 (Mapping, 1);
		mapping->inside = g_object_ref (from);
		mapping->target = router->mapping == LRG_ROUTER_RULE_ANY ? NULL : g_object_ref (to);
		mapping->contacts = g_array_new (FALSE, FALSE, sizeof (Contact));
		g_array_set_clear_func (mapping->contacts, (GDestroyNotify) contact_clear);
		while (router->next_port < FIRST_PORT || !port_is_free (router, router->next_port))
			router->next_port = router->next_port < FIRST_PORT ? FIRST_PORT : (guint16) (router->next_port + 1);
		mapping->port = router->next_port++;
		g_ptr_array_add (router->mappings, mapping);
	}
	mapping->used = self->now;
	for (i = 0; i < mapping->contacts->len; i++)
	{
		Contact *known = &g_array_index (mapping->contacts, Contact, i);

		if (same (known->address, to))
		{
			known->at = self->now;
			break;
		}
	}
	if (i == mapping->contacts->len)
	{
		contact.address = g_object_ref (to);
		contact.at = self->now;
		g_array_append_val (mapping->contacts, contact);
	}
	return make_address (router->address, mapping->port);
}

/* Who inside gets what @from sent to @port of the router; NULL: nobody */
static GInetSocketAddress *
come_in (LrgVirtualInternet *self,
         Router             *router,
         GInetSocketAddress *from,
         guint16             port)
{
	guint i;
	guint k;

	forget_old (self, router);
	for (i = 0; i < router->mappings->len; i++)
	{
		const Mapping *mapping = g_ptr_array_index (router->mappings, i);

		if (mapping->port != port)
			continue;
		if (router->filtering == LRG_ROUTER_RULE_ANY)
			return g_object_ref (mapping->inside);
		for (k = 0; k < mapping->contacts->len; k++)
			if (matches (router->filtering, g_array_index (mapping->contacts, Contact, k).address, from))
				return g_object_ref (mapping->inside);
		return NULL;
	}
	return NULL;
}

/* ==========================================================================
 * Datagrams
 * ========================================================================== */

static void
send_from (VirtualSocket      *socket,
           GInetSocketAddress *to,
           gconstpointer       data,
           gsize               size)
{
	LrgVirtualInternet            *self = socket->net;
	g_autoptr(GInetSocketAddress)  from = g_object_ref (socket->address);
	GInetAddress                  *target = g_inet_socket_address_get_address (to);
	Flight                        *flight;
	gboolean                       crosses;
	guint                          network = socket->network;
	guint                          left = 0;
	guint                          hops;
	/* always both, so that one loss does not change all later delays */
	gdouble                        lost = lrg_random_stream_next_double (self->random);
	gdouble                        late = lrg_random_stream_next_double (self->random);

	/* out through the routers, until it is where the destination lives */
	for (hops = 0; network != 0 && !lives_in (self, network, target) && hops < MOST_HOPS; hops++)
	{
		Router             *router = get_router (self, network);
		GInetSocketAddress *outside;

		if (router == NULL)
			return;
		outside = go_out (self, router, from, to);
		g_object_unref (from);
		from = outside;
		left = network;
		network = router->behind;
	}
	crosses = network == 0;
	if (crosses)
	{
		Line *line = get_line (self, g_inet_socket_address_get_address (from));

		line->out[0]++;
		line->out[1] += size;
		if (line->cut)
			return;
	}
	if (crosses && lost < self->loss)
		return;

	flight = g_new0 (Flight, 1);
	flight->at = self->now + (self->latency + self->jitter * late) * (crosses ? 1.0 : 0.1);
	flight->number = self->sent++;
	flight->network = network;
	flight->left = left;
	flight->from = g_steal_pointer (&from);
	flight->to = g_object_ref (to);
	flight->data = g_bytes_new (data, size);
	g_ptr_array_add (self->flights, flight);
}

/* It is there: in through the routers, to a socket or nowhere */
static void
arrive (LrgVirtualInternet *self,
        Flight             *flight)
{
	guint hops;
	guint i;

	if (flight->network == 0)
	{
		Line *line = get_line (self, g_inet_socket_address_get_address (flight->to));

		if (line->cut)
			goto lost;
		line->in[0]++;
		line->in[1] += g_bytes_get_size (flight->data);
	}
	for (hops = 0; hops < MOST_HOPS; hops++)
	{
		guint               number = find_router (self, flight->network, g_inet_socket_address_get_address (flight->to));
		Router             *router = get_router (self, number);
		GInetSocketAddress *inside;

		if (router == NULL)
			break;
		if (number == flight->left && !router->hairpin)
			goto lost;
		inside = come_in (self, router, flight->from, g_inet_socket_address_get_port (flight->to));
		if (inside == NULL)
			goto lost;
		g_object_unref (flight->to);
		flight->to = inside;
		flight->network = number;
	}
	for (i = 0; i < self->sockets->len; i++)
	{
		VirtualSocket *socket = g_ptr_array_index (self->sockets, i);

		if (socket->network == flight->network && same (socket->address, flight->to) &&
		    g_queue_get_length (&socket->waiting) < MOST_WAITING)
		{
			g_queue_push_tail (&socket->waiting, flight);
			return;
		}
	}
lost:
	flight_free (flight);
}

static gint
compare_flights (gconstpointer a,
                 gconstpointer b)
{
	const Flight *x = *(const Flight *const *) a;
	const Flight *y = *(const Flight *const *) b;

	if (x->at != y->at)
		return x->at < y->at ? -1 : 1;
	return x->number < y->number ? -1 : 1;
}

static void
land (LrgVirtualInternet *self)
{
	g_autoptr(GPtrArray) here = NULL;
	guint                i;

	for (i = self->flights->len; i > 0; i--)
	{
		Flight *flight = g_ptr_array_index (self->flights, i - 1);

		if (flight->at > self->now)
			continue;
		if (here == NULL)
			here = g_ptr_array_new ();
		g_ptr_array_add (here, g_ptr_array_steal_index_fast (self->flights, i - 1));
	}
	if (here == NULL)
		return;
	g_ptr_array_sort (here, compare_flights);
	for (i = 0; i < here->len; i++)
		arrive (self, g_ptr_array_index (here, i));
}

void
lrg_virtual_internet_advance (LrgVirtualInternet *self,
                              gdouble             seconds)
{
	g_return_if_fail (LRG_IS_VIRTUAL_INTERNET (self));
	g_return_if_fail (seconds >= 0.0);

	self->now += seconds;
	land (self);
}

/* ==========================================================================
 * Sockets
 * ========================================================================== */

static void
virtual_socket_send (LrgDatagramSocket  *socket,
                     GInetSocketAddress *to,
                     gconstpointer       data,
                     gsize               size)
{
	send_from (VIRTUAL_SOCKET (socket), to, data, size);
}

static GBytes *
virtual_socket_receive (LrgDatagramSocket   *socket,
                        GInetSocketAddress **from)
{
	VirtualSocket *self = VIRTUAL_SOCKET (socket);
	Flight        *flight;
	GBytes        *data;

	land (self->net);
	flight = g_queue_pop_head (&self->waiting);
	if (flight == NULL)
		return NULL;
	*from = g_steal_pointer (&flight->from);
	data = g_steal_pointer (&flight->data);
	flight_free (flight);
	return data;
}

static GInetSocketAddress *
virtual_socket_get_local_address (LrgDatagramSocket *socket)
{
	return VIRTUAL_SOCKET (socket)->address;
}

static void
virtual_socket_iface_init (LrgDatagramSocketInterface *iface)
{
	iface->send = virtual_socket_send;
	iface->receive = virtual_socket_receive;
	iface->get_local_address = virtual_socket_get_local_address;
}

static void
virtual_socket_finalize (GObject *object)
{
	VirtualSocket *self = VIRTUAL_SOCKET (object);

	if (self->net != NULL)
		g_ptr_array_remove_fast (self->net->sockets, self);
	g_clear_object (&self->net);
	g_clear_object (&self->address);
	g_queue_clear_full (&self->waiting, (GDestroyNotify) flight_free);

	G_OBJECT_CLASS (virtual_socket_parent_class)->finalize (object);
}

static void
virtual_socket_class_init (VirtualSocketClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = virtual_socket_finalize;
}

static void
virtual_socket_init (VirtualSocket *self)
{
	g_queue_init (&self->waiting);
}

LrgDatagramSocket *
lrg_virtual_internet_open (LrgVirtualInternet  *self,
                           guint                router,
                           const gchar         *address,
                           guint16              port,
                           GError             **error)
{
	g_autoptr(GInetAddress)       inet = NULL;
	g_autoptr(GInetSocketAddress) local = NULL;
	VirtualSocket                *socket;
	guint                         i;

	g_return_val_if_fail (LRG_IS_VIRTUAL_INTERNET (self), NULL);
	g_return_val_if_fail (address != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	inet = g_inet_address_new_from_string (address);
	if (inet == NULL || (router != 0 && get_router (self, router) == NULL))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		             inet == NULL ? "'%s' is not a numeric IP address" : "There is no such router for %s", address);
		return NULL;
	}
	if (port == 0)
		port = (guint16) (20000u + self->sockets->len);
	local = make_address (inet, port);
	for (i = 0; i < self->sockets->len; i++)
	{
		const VirtualSocket *other = g_ptr_array_index (self->sockets, i);

		if (other->network == router && same (other->address, local))
			break;
	}
	if (i < self->sockets->len || find_router (self, router, inet) != 0)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_ADDRESS_IN_USE, "%s:%u is taken", address, port);
		return NULL;
	}
	socket = g_object_new (TYPE_VIRTUAL_SOCKET, NULL);
	socket->net = g_object_ref (self);
	socket->network = router;
	socket->address = g_steal_pointer (&local);
	g_ptr_array_add (self->sockets, socket);
	return LRG_DATAGRAM_SOCKET (socket);
}
