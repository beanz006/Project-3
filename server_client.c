#include "server.h"

#include <errno.h>
#include <sys/time.h>

// USE THESE LOCKS AND COUNTER TO SYNCHRONIZE
extern int numReaders;
extern pthread_mutex_t rw_lock;
extern pthread_mutex_t mutex;

extern struct node *head;

extern const char *server_MOTD;


/*
 *Main thread for each client.  Receives all messages
 *and passes the data off to the correct function.  Receives
 *a pointer to the file descriptor for the socket the thread
 *should listen on
 */

char *trimwhitespace(char *str)
{
  char *end;

  // Trim leading space
  while(isspace((unsigned char)*str)) str++;

  if(*str == 0)  // All spaces?
    return str;

  // Trim trailing space
  end = str + strlen(str) - 1;
  while(end > str && isspace((unsigned char)*end)) end--;

  // Write new null terminator character
  end[1] = '\0';

  return str;
}

/* Readers share the lists. A writer closes the gate until they finish. */
static pthread_cond_t readers_done = PTHREAD_COND_INITIALIZER;
static pthread_cond_t clients_done = PTHREAD_COND_INITIALIZER;
static int active_clients;

static void lock_read(void)
{
   pthread_mutex_lock(&rw_lock);
   pthread_mutex_lock(&mutex);
   ++numReaders;
   pthread_mutex_unlock(&mutex);
   pthread_mutex_unlock(&rw_lock);
}

static void unlock_read(void)
{
   pthread_mutex_lock(&mutex);
   if (--numReaders == 0) pthread_cond_signal(&readers_done);
   pthread_mutex_unlock(&mutex);
}

static void lock_write(void)
{
   pthread_mutex_lock(&rw_lock);
   pthread_mutex_lock(&mutex);
   while (numReaders != 0) pthread_cond_wait(&readers_done, &mutex);
   pthread_mutex_unlock(&mutex);
}

static void unlock_write(void)
{
   pthread_mutex_unlock(&rw_lock);
}

static void send_text(int socket, const char *text)
{
   size_t remaining = strlen(text);
   while (remaining > 0) {
      ssize_t written = send(socket, text, remaining, MSG_NOSIGNAL);
      if (written < 0 && errno == EINTR) continue;
      if (written <= 0) return;
      text += written;
      remaining -= (size_t)written;
   }
}

static void unregister_user(struct node *user)
{
   for (struct room *room = rooms; room != NULL; room = room->next)
      removeMember(&room->members, user);
   while (user->peers != NULL) {
      struct node *peer = user->peers->user;
      removeMember(&peer->peers, user);
      removeMember(&user->peers, peer);
   }
   removeU(&head, user);
}

int start_client(int client)
{
   char username[30];
   snprintf(username, sizeof(username), "guest%d", client);
   struct timeval send_timeout = { .tv_sec = 1 };
   setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &send_timeout, sizeof(send_timeout));

   sigset_t signals, previous;
   sigemptyset(&signals);
   sigaddset(&signals, SIGINT);
   sigaddset(&signals, SIGTERM);
   if (pthread_sigmask(SIG_BLOCK, &signals, &previous) != 0) return -1;

   lock_write();
   head = insertFirstU(head, client, username);
   struct node *user = findSocket(head, client);
   struct room *lobby = findRoom(rooms, DEFAULT_ROOM);
   int result = -1;
   if (user != NULL && addMember(&lobby->members, user)) {
      pthread_t worker;
      pthread_mutex_lock(&mutex);
      ++active_clients;
      pthread_mutex_unlock(&mutex);
      result = pthread_create(&worker, NULL, client_receive, user);
      if (result == 0) {
         pthread_detach(worker);
         send_text(client, server_MOTD);
      } else {
         pthread_mutex_lock(&mutex);
         --active_clients;
         pthread_mutex_unlock(&mutex);
      }
   }
   if (result != 0 && user != NULL) unregister_user(user);
   unlock_write();
   pthread_sigmask(SIG_SETMASK, &previous, NULL);
   return result;
}

void stop_clients(void)
{
   lock_write();
   for (struct node *user = head; user != NULL; user = user->next)
      shutdown(user->socket, SHUT_RDWR);
   unlock_write();

   pthread_mutex_lock(&mutex);
   while (active_clients != 0) pthread_cond_wait(&clients_done, &mutex);
   pthread_mutex_unlock(&mutex);
   pthread_cond_destroy(&clients_done);
   pthread_cond_destroy(&readers_done);
}

static bool can_receive(const struct node *sender, const struct node *recipient)
{
   if (hasMember(sender->peers, recipient)) return true;
   for (struct room *room = rooms; room != NULL; room = room->next)
      if (hasMember(room->members, sender) &&
          hasMember(room->members, recipient)) return true;
   return false;
}

static void list_rooms(int client)
{
   send_text(client, "[Groups: ");
   for (struct room *room = rooms; room != NULL; room = room->next) {
      send_text(client, room->name);
      if (room->next != NULL) send_text(client, ", ");
   }
   send_text(client, "]\n");
}

static void list_members(int client, const struct member *members,
                         const struct node *self)
{
   const char *separator = "";
   for (; members != NULL; members = members->next) {
      if (members->user == self) continue;
      send_text(client, separator);
      send_text(client, "(");
      send_text(client, members->user->username);
      send_text(client, ")");
      separator = ", ";
   }
}

static void list_users(const struct node *self)
{
   int client = self->socket;
   if (self->peers != NULL) {
      send_text(client, "[DM USERS<");
      list_members(client, self->peers, self);
      send_text(client, ">]\n");
   }
   for (struct room *room = rooms; room != NULL; room = room->next) {
      if (!hasMember(room->members, self)) continue;
      send_text(client, "[GROUP: ");
      send_text(client, room->name);
      send_text(client, " USERS<");
      list_members(client, room->members, self);
      send_text(client, ">]\n");
   }
}

static bool reserved_guest_name(const char *name)
{
   return strncmp(name, "guest", 5) == 0 && name[5] != '\0' &&
          name[5 + strspn(name + 5, "0123456789")] == '\0';
}

static const char *help_text = "login <username> - \"login with username\" \ncreate <room> - \"create a room\" \njoin <room> - \"join a room\" \nleave <room> - \"leave a room\" \nusers - \"list all users\" \nrooms -  \"list all rooms\" \nconnect <user> - \"connect to user\" \nexit - \"exit chat\" \ndisconnect <user> - \"disconnect from user\" \nlogout - \"exit chat\" \n";

void *client_receive(void *ptr) {
   struct node *self = ptr;
   int client = self->socket;
   FILE *input = fdopen(client, "r");
   char buffer[MAXBUFF], sbuffer[MAXBUFF + 64], cmd[MAXBUFF];

   // Process complete command lines, including multiple lines in one read.
   while (input != NULL && fgets(buffer, sizeof(buffer), input) != NULL) {
      if (strchr(buffer, '\n') == NULL && !feof(input)) {
         int ch;
         while ((ch = fgetc(input)) != '\n' && ch != EOF) {}
         lock_read();
         send_text(client, "Input line is too long.\n\nchat>");
         unlock_read();
         continue;
      }

      strcpy(cmd, buffer);
      char *save;
      char *arguments[2];
      arguments[0] = strtok_r(trimwhitespace(cmd), " \t\r\n", &save);
      arguments[1] = strtok_r(NULL, " \t\r\n", &save);
      const char *command = arguments[0] == NULL ? "" : arguments[0];
      char *name = arguments[1];

      if (strcmp(command, "exit") == 0 || strcmp(command, "logout") == 0)
         break;

      bool read_only = strcmp(command, "rooms") == 0 ||
                       strcmp(command, "users") == 0 ||
                       strcmp(command, "help") == 0 || *command == '\0';
      if (read_only) lock_read();
      else lock_write();

      bool prompt = true;
      const char *error = NULL;
      bool valid_name = name != NULL && strlen(name) < sizeof(self->username);
      if (strcmp(command, "create") == 0) {
         if (!valid_name) error = "Usage: create <room>\n";
         else if (findRoom(rooms, name) != NULL) error = "Room already exists.\n";
         else if (!addRoom(&rooms, name)) error = "Unable to create room.\n";
      } else if (strcmp(command, "join") == 0 || strcmp(command, "leave") == 0) {
         struct room *room = valid_name ? findRoom(rooms, name) : NULL;
         if (room == NULL) error = "Room not found.\n";
         else if (strcmp(command, "leave") == 0) removeMember(&room->members, self);
         else if (!addMember(&room->members, self)) error = "Unable to join room.\n";
      } else if (strcmp(command, "connect") == 0 || strcmp(command, "disconnect") == 0) {
         struct node *peer = valid_name ? findU(head, name) : NULL;
         if (peer == NULL || peer == self) {
            error = "Choose another connected user.\n";
         } else if (strcmp(command, "disconnect") == 0) {
            removeMember(&self->peers, peer);
            removeMember(&peer->peers, self);
         } else if (!addMember(&self->peers, peer) || !addMember(&peer->peers, self)) {
            removeMember(&self->peers, peer);
            removeMember(&peer->peers, self);
            error = "Unable to connect to user.\n";
         }
      } else if (strcmp(command, "rooms") == 0) {
         list_rooms(client);
      } else if (strcmp(command, "users") == 0) {
         list_users(self);
      } else if (strcmp(command, "login") == 0) {
         if (!valid_name) {
            error = "Usage: login <username>\n";
         } else if (strcmp(self->username, name) != 0) {
            if (reserved_guest_name(name) || findU(head, name) != NULL)
               error = "Username is unavailable.\n";
            else
               strcpy(self->username, name);
         }
      } else if (strcmp(command, "help") == 0) {
         send_text(client, help_text);
      } else if (*command != '\0') {
         // Send the message once to each user sharing a room or direct connection.
         snprintf(sbuffer, sizeof(sbuffer), "\n::%s> %s\nchat>", self->username, buffer);
         for (struct node *user = head; user != NULL; user = user->next)
            if (user != self && can_receive(self, user))
               send_text(user->socket, sbuffer);
         prompt = false;
      }

      if (error != NULL) send_text(client, error);
      if (prompt) send_text(client, "\nchat>");
      if (read_only) unlock_read();
      else unlock_write();
   }

   lock_write();
   unregister_user(self);
   if (input != NULL) fclose(input);
   else close(client);
   unlock_write();

   pthread_mutex_lock(&mutex);
   if (--active_clients == 0) pthread_cond_signal(&clients_done);
   pthread_mutex_unlock(&mutex);
   return NULL;
}
